// Copyright 2026 Fiavaion
// SPDX-License-Identifier: Apache-2.0

#include "RoscCamServer.h"

#include "CineCameraActor.h"
#include "CineCameraComponent.h"
#include "Common/TcpSocketBuilder.h"
#include "Common/UdpSocketBuilder.h"
#include "Dom/JsonObject.h"
#include "Editor.h"
#include "EngineUtils.h"
#include "HAL/PlatformTime.h"
#include "ILiveLinkClient.h"
#include "ILiveLinkSource.h"
#include "Interfaces/IPluginManager.h"
#include "Interfaces/IPv4/IPv4Endpoint.h"
#include "LevelSequence.h"
#include "LiveLinkSourceSettings.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Roles/LiveLinkTransformRole.h"
#include "Roles/LiveLinkTransformTypes.h"
#include "RoscCam.h"
#include "RoscCamPicture.h"
#include "RoscCameraDatabase.h"
#include "RoscCameraEditing.h"
#include "RoscCameraPackageComponent.h"
#include "RoscCameraTarget.h"
#include "RoscEditorSettings.h"
#include "RoscFocusEditing.h"
#include "RoscGripEditing.h"
#include "RoscOperatingSubsystem.h"
#include "RoscOperator.h"
#include "RoscRig.h"
#include "RoscRigTypes.h"
#include "RoscTake.h"
#include "RoscUnits.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "SocketSubsystem.h"
#include "Sockets.h"

#if PLATFORM_WINDOWS
// windows.h comes through the engine's wrapper, which takes back the names it defines over the engine's own.
#include "Windows/WindowsHWrapper.h"
#include "Windows/AllowWindowsPlatformTypes.h"
THIRD_PARTY_INCLUDES_START
#include <winsock2.h>
#include <iphlpapi.h>
THIRD_PARTY_INCLUDES_END
#include "Windows/HideWindowsPlatformTypes.h"
// One name the wrapper leaves defined, which FImageUtils::LoadImage needs in whatever file a unity build puts after this one.
#undef LoadImage
#endif

#define LOCTEXT_NAMESPACE "RoscCamServer"

namespace
{
	/** The smallest picture sent (ADR-014); a frame of another shape keeps this much on both sides. */
	constexpr int32 PictureWidth = 960;
	constexpr int32 PictureHeight = 540;
	constexpr double PictureFramesPerSecond = 24.0;

	constexpr double AnnounceInterval = 1.0;
	constexpr double StateInterval = 0.5;
	/** A paired app sends its motion many times a second; one silent this long has gone. */
	constexpr double SilenceSeconds = 5.0;
	/** A device waiting to be paired sends nothing while its user reads and types the code. */
	constexpr double PairingSilenceSeconds = 120.0;
	constexpr double MotionArrivingSeconds = 0.5;
	/** How long the addresses of this computer are kept before the network is asked again. */
	constexpr double AddressesKeptSeconds = 2.0;
	/** Wrong codes a device may type before it is let go and has to connect again for a new one. */
	constexpr int32 PairingTries = 3;
	constexpr int32 DeviceNameLength = 40;

	ISocketSubsystem* GetSockets()
	{
		return ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
	}

	void DestroySocket(FSocket*& Socket)
	{
		if (Socket != nullptr)
		{
			Socket->Close();
			GetSockets()->DestroySocket(Socket);
			Socket = nullptr;
		}
	}

	/** The socket devices connect to, or null when the port cannot be had. Shared lets it be bound over a port another socket made this way holds. */
	FSocket* MakeListenSocket(const bool bShared)
	{
		return FTcpSocketBuilder(TEXT("RoscCam server"))
			.AsNonBlocking()
			.AsReusable(bShared)
			.BoundToEndpoint(FIPv4Endpoint(FIPv4Address::Any, Rosc::Cam::ServerPort))
			.Listening(2)
			.WithSendBufferSize(1024 * 1024);
	}

#if PLATFORM_MAC
	/** Whether a program on this machine is listening on the server's port. */
	bool IsServerPortAnswered()
	{
		FSocket* Probe = FTcpSocketBuilder(TEXT("RoscCam port probe")).AsBlocking();
		const bool bAnswered = Probe != nullptr && Probe->Connect(*FIPv4Endpoint(FIPv4Address::InternalLoopback, Rosc::Cam::ServerPort).ToInternetAddr());
		DestroySocket(Probe);
		return bAnswered;
	}
#endif

	/**
	 * The address this computer's default route leaves from, or empty when it has none. A datagram
	 * socket is pointed at an address on no network (TEST-NET-1, RFC 5737); nothing is sent.
	 */
	FString GetRouteAddress()
	{
		FString Text;
		FSocket* Probe = FUdpSocketBuilder(TEXT("RoscCam route probe")).Build();
		if (Probe != nullptr && Probe->Connect(*FIPv4Endpoint(FIPv4Address(192, 0, 2, 1), 9).ToInternetAddr()))
		{
			const TSharedRef<FInternetAddr> Local = GetSockets()->CreateInternetAddr();
			Probe->GetAddress(*Local);
			uint32 Ip = 0;
			Local->GetIp(Ip);
			Text = FIPv4Address(Ip).ToString();
		}
		DestroySocket(Probe);
		return Text;
	}

#if PLATFORM_WINDOWS
	/**
	 * The IPv4 addresses of the adapters with no gateway: host-only networks, such as the virtual
	 * switch of WSL or of a virtual machine, which no other device can reach.
	 */
	TArray<FString> GetHostOnlyAddresses()
	{
		TArray<FString> Addresses;
		const ULONG Flags = GAA_FLAG_INCLUDE_GATEWAYS | GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER | GAA_FLAG_SKIP_FRIENDLY_NAME;
		ULONG Size = 0;
		if (::GetAdaptersAddresses(AF_INET, Flags, nullptr, nullptr, &Size) != ERROR_BUFFER_OVERFLOW)
		{
			return Addresses;
		}
		TArray<uint8> Buffer;
		Buffer.SetNumUninitialized(Size);
		IP_ADAPTER_ADDRESSES* const First = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(Buffer.GetData());
		if (::GetAdaptersAddresses(AF_INET, Flags, nullptr, First, &Size) != NO_ERROR)
		{
			return Addresses;
		}
		for (const IP_ADAPTER_ADDRESSES* Adapter = First; Adapter != nullptr; Adapter = Adapter->Next)
		{
			if (Adapter->FirstGatewayAddress != nullptr)
			{
				continue;
			}
			for (const IP_ADAPTER_UNICAST_ADDRESS* Unicast = Adapter->FirstUnicastAddress; Unicast != nullptr; Unicast = Unicast->Next)
			{
				const uint8* Bytes = reinterpret_cast<const uint8*>(&reinterpret_cast<const sockaddr_in*>(Unicast->Address.lpSockaddr)->sin_addr);
				Addresses.Add(FString::Printf(TEXT("%u.%u.%u.%u"), Bytes[0], Bytes[1], Bytes[2], Bytes[3]));
			}
		}
		return Addresses;
	}
#else
	/** Elsewhere the adapters do not say which networks are host-only, so all are offered. */
	TArray<FString> GetHostOnlyAddresses()
	{
		return TArray<FString>();
	}
#endif

	TSharedPtr<FJsonObject> ParseJson(const FString& Json)
	{
		TSharedPtr<FJsonObject> Object;
		const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Json);
		return FJsonSerializer::Deserialize(Reader, Object) ? Object : nullptr;
	}

	FString GetString(const TSharedPtr<FJsonObject>& Object, const TCHAR* Field)
	{
		FString Value;
		if (Object.IsValid())
		{
			Object->TryGetStringField(Field, Value);
		}
		return Value;
	}

	FString WriteJson(const TSharedRef<FJsonObject>& Object)
	{
		FString Json;
		const TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Writer = TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Json);
		FJsonSerializer::Serialize(Object, Writer);
		return Json;
	}

	TArray<TSharedPtr<FJsonValue>> ToJsonStrings(const TArray<FString>& Lines)
	{
		TArray<TSharedPtr<FJsonValue>> Values;
		for (const FString& Line : Lines)
		{
			Values.Add(MakeShared<FJsonValueString>(Line));
		}
		return Values;
	}

	/** An entry of a Catalogue list that the app sends back by its id. */
	TSharedPtr<FJsonValue> ToJsonChoice(const FString& Id, const FString& Name)
	{
		const TSharedRef<FJsonObject> Choice = MakeShared<FJsonObject>();
		Choice->SetStringField(TEXT("id"), Id);
		Choice->SetStringField(TEXT("name"), Name);
		return MakeShared<FJsonValueObject>(Choice);
	}

	/** The level's cine cameras, in the order the panel's camera picker lists them. */
	TArray<ACineCameraActor*> GetLevelCameras()
	{
		TArray<ACineCameraActor*> Cameras;
		if (const UWorld* World = GEditor->GetEditorWorldContext().World())
		{
			for (TActorIterator<ACineCameraActor> It(World); It; ++It)
			{
				Cameras.Add(*It);
			}
		}
		return Cameras;
	}

	/** The lens kits in the order of the Camera tab's menu: the spherical, then the anamorphic. */
	TArray<const FRoscLensKit*> GetLensKits()
	{
		TArray<const FRoscLensKit*> Kits;
		for (const bool bAnamorphic : { false, true })
		{
			for (const FRoscLensKit& Kit : FRoscCameraDatabase::Get().GetLensKits())
			{
				if (Kit.IsAnamorphic() == bAnamorphic)
				{
					Kits.Add(&Kit);
				}
			}
		}
		return Kits;
	}

	/** The take's smoothing levels in the Grip tab's order. */
	constexpr ERoscTakeSmoothing Smoothings[] = { ERoscTakeSmoothing::Off, ERoscTakeSmoothing::Light, ERoscTakeSmoothing::Medium, ERoscTakeSmoothing::Heavy };

	/** The operator's styles in the Grip tab's order. */
	TArray<ERoscOperatorStyle> GetStyles()
	{
		const UEnum* Enum = StaticEnum<ERoscOperatorStyle>();
		TArray<ERoscOperatorStyle> Styles;
		// The last entry of a reflected enum is its hidden maximum.
		for (int32 Index = 0; Index < Enum->NumEnums() - 1; ++Index)
		{
			Styles.Add(static_cast<ERoscOperatorStyle>(Enum->GetValueByIndex(Index)));
		}
		return Styles;
	}

	FText MissingField(const TCHAR* Field)
	{
		return FText::Format(LOCTEXT("MissingField", "The control came without its \"{0}\". Update RoscCam."), FText::FromString(Field));
	}

	/** A number a control sends, within a range; false with the reason when it is missing or out of the range. */
	bool ReadNumber(const FJsonObject& Control, const TCHAR* Field, double Min, double Max, double& OutValue, FText& OutError)
	{
		if (!Control.TryGetNumberField(Field, OutValue))
		{
			OutError = MissingField(Field);
			return false;
		}
		if (OutValue < Min || OutValue > Max)
		{
			OutError = FText::Format(LOCTEXT("OutOfRange", "{0} is out of range: it goes from {1} to {2}."),
				Rosc::Units::FormatNumber(OutValue, 1), Rosc::Units::FormatNumber(Min, 1), Rosc::Units::FormatNumber(Max, 1));
			return false;
		}
		return true;
	}

	/** An index a control sends into a list of this many; false with the reason when it is missing or not on the list. */
	bool ReadIndex(const FJsonObject& Control, const TCHAR* Field, int32 Count, int32& OutIndex, FText& OutError)
	{
		double Value = 0.0;
		if (!Control.TryGetNumberField(Field, Value))
		{
			OutError = MissingField(Field);
			return false;
		}
		if (Value != FMath::RoundToDouble(Value) || Value < 0.0 || Value >= Count)
		{
			OutError = LOCTEXT("NotOnList", "That is not on the list any more. Choose again.");
			return false;
		}
		OutIndex = static_cast<int32>(Value);
		return true;
	}

	/** An id a control sends; false with the reason when it is missing. */
	bool ReadId(const FJsonObject& Control, FString& OutId, FText& OutError)
	{
		if (!Control.TryGetStringField(TEXT("id"), OutId))
		{
			OutError = MissingField(TEXT("id"));
			return false;
		}
		return true;
	}

	/** Changes the camera's package as the Camera tab does; the notice it gives, if any, becomes the message. */
	bool EditPackage(URoscCameraPackageComponent* Component, const FText& Description, TFunctionRef<void(FRoscCameraPackage&)> Edit, FText& OutMessage)
	{
		if (Component == nullptr)
		{
			OutMessage = LOCTEXT("NoPackage", "The camera has no camera package. Build one in the Camera tab.");
			return false;
		}
		FText Notice;
		const bool bOk = Rosc::CameraEditing::EditPackage(Component, Description, Edit, OutMessage, &Notice);
		if (bOk)
		{
			OutMessage = Notice;
		}
		return bOk;
	}

	/** The Grip tab's Move time, Ease in and Ease out of the move into a mark, set together as one undo step, within the tab's ranges. */
	bool SetMoveTiming(URoscOperatingSubsystem& Operating, ARoscRig& Rig, int32 MarkIndex, const FJsonObject& Control, FText& OutMessage)
	{
		double Seconds = 0.0;
		double EaseIn = 0.0;
		double EaseOut = 0.0;
		if (MarkIndex == 0)
		{
			OutMessage = LOCTEXT("FirstMarkTiming", "The first mark has no move into it: a move starts from it.");
			return false;
		}
		if (!ReadNumber(Control, TEXT("seconds"), 0.1, 600.0, Seconds, OutMessage) || !ReadNumber(Control, TEXT("easeIn"), 0.0, 100.0, EaseIn, OutMessage)
			|| !ReadNumber(Control, TEXT("easeOut"), 0.0, 100.0, EaseOut, OutMessage))
		{
			return false;
		}
		if (EaseIn + EaseOut > 100.0)
		{
			OutMessage = LOCTEXT("EasesTooLong", "Ease in and ease out share the move: together they come to 100 % at most.");
			return false;
		}
		const FText Description = LOCTEXT("ChangeMoveTiming", "Change Move Timing");
		Operating.EditOperatedRig(&Rig, Description, [&Rig, &Description, MarkIndex, Seconds, EaseIn, EaseOut]
		{
			Rosc::GripEditing::EditRig(&Rig, Description, [MarkIndex, Seconds, EaseIn, EaseOut](ARoscRig& Edited)
			{
				FRoscMoveTiming& Timing = Edited.Marks[MarkIndex].Arrival;
				Timing.DurationSeconds = Seconds;
				Timing.EaseInFraction = EaseIn / 100.0;
				Timing.EaseOutFraction = EaseOut / 100.0;
			});
		});
		return true;
	}

	/** What the device calls itself, kept to letters a list and a Live Link subject can show. */
	FString CleanDeviceName(const FString& Name)
	{
		FString Clean;
		for (const TCHAR Character : Name.Left(DeviceNameLength))
		{
			Clean.AppendChar(FChar::IsPrint(Character) ? Character : TEXT(' '));
		}
		Clean.TrimStartAndEndInline();
		return Clean.IsEmpty() ? FString(TEXT("Device")) : Clean;
	}

	FString GetEditorName()
	{
		const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("Rosc"));
		return Plugin.IsValid() ? FString::Printf(TEXT("Rosc %s"), *Plugin->GetDescriptor().VersionName) : FString(TEXT("Rosc"));
	}

	/** The picture for a camera whose view is this wide for its height: at least the smallest picture both ways. */
	FIntPoint GetPictureSize(double Aspect)
	{
		if (Aspect <= UE_SMALL_NUMBER)
		{
			return FIntPoint(PictureWidth, PictureHeight);
		}
		const double Smallest = double(PictureWidth) / PictureHeight;
		return Aspect >= Smallest
			? FIntPoint(FMath::RoundToInt32(PictureHeight * Aspect / 2.0) * 2, PictureHeight)
			: FIntPoint(PictureWidth, FMath::RoundToInt32(PictureWidth / Aspect / 2.0) * 2);
	}
}

/** The Live Link source a paired device's motion comes in through. */
class FRoscCamLiveLinkSource : public ILiveLinkSource
{
public:
	virtual void ReceiveClient(ILiveLinkClient* InClient, FGuid InSourceGuid) override
	{
		Client = InClient;
		Guid = InSourceGuid;
	}
	virtual bool IsSourceStillValid() const override { return true; }
	virtual bool RequestSourceShutdown() override
	{
		Client = nullptr;
		return true;
	}
	virtual FText GetSourceType() const override { return LOCTEXT("SourceType", "RoscCam"); }
	virtual FText GetSourceMachineName() const override { return FText::FromString(FPlatformProcess::ComputerName()); }
	virtual FText GetSourceStatus() const override { return Subject.IsNone() ? LOCTEXT("SourceWaiting", "Waiting for a device") : LOCTEXT("SourcePaired", "Paired"); }

	void AddSubject(FName Name)
	{
		RemoveSubject();
		if (Client == nullptr)
		{
			return;
		}
		Subject = Name;
		FLiveLinkStaticDataStruct StaticData(FLiveLinkTransformStaticData::StaticStruct());
		Client->PushSubjectStaticData_AnyThread(FLiveLinkSubjectKey(Guid, Subject), ULiveLinkTransformRole::StaticClass(), MoveTemp(StaticData));
	}

	void RemoveSubject()
	{
		if (Client != nullptr && !Subject.IsNone())
		{
			Client->RemoveSubject_AnyThread(FLiveLinkSubjectKey(Guid, Subject));
		}
		Subject = NAME_None;
	}

	void Push(const FTransform& Transform)
	{
		if (Client == nullptr || Subject.IsNone())
		{
			return;
		}
		FLiveLinkFrameDataStruct Frame(FLiveLinkTransformFrameData::StaticStruct());
		Frame.Cast<FLiveLinkTransformFrameData>()->Transform = Transform;
		Frame.GetBaseData()->WorldTime = FLiveLinkWorldTime(FPlatformTime::Seconds());
		Client->PushSubjectFrameData_AnyThread(FLiveLinkSubjectKey(Guid, Subject), MoveTemp(Frame));
	}

	FName GetSubject() const { return Subject; }

private:
	ILiveLinkClient* Client = nullptr;
	FGuid Guid;
	FName Subject;
};

struct URoscCamServer::FConnection
{
	FSocket* Socket = nullptr;
	Rosc::Cam::FMessageReader Reader;
	TArray<uint8> Out;
	FString DeviceName;
	FString PairingCode;
	int32 WrongCodes = 0;
	bool bSaidHello = false;
	bool bPaired = false;
	double LastHeardSeconds = 0.0;
	double LastMotionSeconds = -1.0;
	/** Started afresh with each connection, so with each pairing. */
	Rosc::Cam::FDeviceTracking Tracking;
};

URoscCamServer* URoscCamServer::Get()
{
	return GEditor != nullptr ? GEditor->GetEditorSubsystem<URoscCamServer>() : nullptr;
}

void URoscCamServer::Deinitialize()
{
	Stop();
	Super::Deinitialize();
}

bool URoscCamServer::Start(ACineCameraActor* InCamera, FText& OutError)
{
	if (InCamera == nullptr)
	{
		OutError = LOCTEXT("NoCamera", "Choose a camera for RoscCam first.");
		return false;
	}
	if (IsRunning())
	{
		Camera = InCamera;
		LastStateJson.Reset();
		return true;
	}

	// Not shared, so a second editor is told the port is taken instead of taking it over.
	ListenSocket = MakeListenSocket(false);
#if PLATFORM_MAC
	// macOS keeps a port for half a minute after the server has closed a device's connection, with nobody
	// listening on it. A port that no program answers on is taken back; one that answers is another program's.
	if (ListenSocket == nullptr && !IsServerPortAnswered())
	{
		ListenSocket = MakeListenSocket(true);
	}
#endif
	if (ListenSocket == nullptr)
	{
		OutError = FText::Format(LOCTEXT("PortTaken", "RoscCam could not listen on port {0}: another program, or another editor running RoscCam, has it. Stop that one and start again."),
			FText::AsNumber(Rosc::Cam::ServerPort, &FNumberFormattingOptions::DefaultNoGrouping()));
		return false;
	}
	// Without the announcement the app can still be given this computer's address.
	AnnounceSocket = FUdpSocketBuilder(TEXT("RoscCam announcement")).AsNonBlocking().WithBroadcast();

	if (ILiveLinkClient* LiveLink = URoscOperatingSubsystem::GetLiveLinkClient())
	{
		LiveLinkSource = MakeShared<FRoscCamLiveLinkSource>();
		LiveLinkSourceGuid = LiveLink->AddSource(LiveLinkSource);
		if (ULiveLinkSourceSettings* Settings = LiveLink->GetSourceSettings(LiveLinkSourceGuid))
		{
			// The newest motion at once: an operator feels any delay added for smoothness.
			Settings->Mode = ELiveLinkSourceMode::Latest;
		}
	}

	Camera = InCamera;
	Random.GenerateNewSeed();
	NextAnnounceSeconds = 0.0;
	LastStateJson.Reset();
	TickerHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateUObject(this, &URoscCamServer::Tick));
	return true;
}

void URoscCamServer::Stop()
{
	CloseConnection();
	if (TickerHandle.IsValid())
	{
		FTSTicker::RemoveTicker(TickerHandle);
		TickerHandle.Reset();
	}
	DestroySocket(ListenSocket);
	DestroySocket(AnnounceSocket);
	if (LiveLinkSource.IsValid())
	{
		if (ILiveLinkClient* LiveLink = URoscOperatingSubsystem::GetLiveLinkClient())
		{
			LiveLink->RemoveSource(LiveLinkSourceGuid);
		}
		LiveLinkSource.Reset();
		LiveLinkSourceGuid.Invalidate();
	}
	Picture.Reset();
	Camera.Reset();
}

bool URoscCamServer::IsPaired() const
{
	return Connection.IsValid() && Connection->bPaired;
}

FString URoscCamServer::GetDeviceName() const
{
	return Connection.IsValid() ? Connection->DeviceName : FString();
}

FString URoscCamServer::GetPairingCode() const
{
	return Connection.IsValid() && !Connection->bPaired ? Connection->PairingCode : FString();
}

FName URoscCamServer::GetSubjectName() const
{
	return LiveLinkSource.IsValid() ? LiveLinkSource->GetSubject() : NAME_None;
}

bool URoscCamServer::IsMotionArriving() const
{
	return IsPaired() && Connection->LastMotionSeconds >= 0.0
		&& FPlatformTime::Seconds() - Connection->LastMotionSeconds < MotionArrivingSeconds;
}

void URoscCamServer::Unpair()
{
	CloseConnection();
}

FString URoscCamServer::GetAddresses()
{
	// The Grip tab asks on every frame, and asking the network opens a socket: the answer is kept a while.
	static FString Text;
	static double AskedSeconds = -AddressesKeptSeconds;
	const double Now = FPlatformTime::Seconds();
	if (Now - AskedSeconds < AddressesKeptSeconds)
	{
		return Text;
	}
	AskedSeconds = Now;
	TArray<TSharedPtr<FInternetAddr>> Addresses;
	GetSockets()->GetLocalAdapterAddresses(Addresses);
	TArray<FString> Adapters;
	for (const TSharedPtr<FInternetAddr>& Address : Addresses)
	{
		if (Address.IsValid() && Address->GetProtocolType() == FNetworkProtocolTypes::IPv4)
		{
			Adapters.Add(Address->ToString(false));
		}
	}
	Text = FString::Join(Rosc::Cam::ChooseAddresses(Adapters, GetHostOnlyAddresses(), GetRouteAddress()), TEXT(", "));
	return Text;
}

bool URoscCamServer::Tick(float DeltaSeconds)
{
	Update();
	return true;
}

void URoscCamServer::Update()
{
	if (!IsRunning())
	{
		return;
	}
	if (!Camera.IsValid())
	{
		// The camera was deleted or its level closed: there is nothing left to operate or show.
		Stop();
		return;
	}
	const double Now = FPlatformTime::Seconds();
	if (Now >= NextAnnounceSeconds)
	{
		Announce();
		NextAnnounceSeconds = Now + AnnounceInterval;
	}
	Accept();
	Receive();
	if (Connection.IsValid() && Now - Connection->LastHeardSeconds > (Connection->bPaired ? SilenceSeconds : PairingSilenceSeconds))
	{
		CloseConnection();
	}
	if (IsPaired())
	{
		const FIntPoint Size = GetPictureSize(Camera->GetCineCameraComponent()->AspectRatio);
		if (!Picture.IsValid() || Picture->GetWidth() != Size.X || Picture->GetHeight() != Size.Y)
		{
			Picture = MakeShared<FRoscCamPicture>(Size.X, Size.Y, PictureFramesPerSecond);
		}
		Picture->Update(Camera.Get(), Now);
		SendPicture();
		// The lists come before the state that points into them.
		SendCatalogue();
		SendState();
	}
	Flush();
}

void URoscCamServer::Accept()
{
	bool bPending = false;
	while (ListenSocket->HasPendingConnection(bPending) && bPending)
	{
		const TSharedRef<FInternetAddr> From = GetSockets()->CreateInternetAddr();
		FSocket* Socket = ListenSocket->Accept(*From, TEXT("RoscCam device"));
		if (Socket == nullptr)
		{
			return;
		}
		Socket->SetNonBlocking(true);
		Socket->SetNoDelay(true);
		if (IsPaired())
		{
			// One device operates at a time; the one paired keeps the camera until it is let go.
			const TSharedRef<FJsonObject> Answer = MakeShared<FJsonObject>();
			Answer->SetBoolField(TEXT("paired"), false);
			Answer->SetStringField(TEXT("reason"), FText::Format(LOCTEXT("AnotherDevice", "{0} is paired with this editor. Unpair it in the Grip tab first."), FText::FromString(Connection->DeviceName)).ToString());
			TArray<uint8> Refusal;
			Rosc::Cam::AppendMessage(Refusal, Rosc::Cam::EMessage::Paired, WriteJson(Answer));
			int32 Sent = 0;
			Socket->Send(Refusal.GetData(), Refusal.Num(), Sent);
			DestroySocket(Socket);
			continue;
		}
		// A device that has not paired yet gives way to the one connecting now.
		CloseConnection();
		Connection = MakeShared<FConnection>();
		Connection->Socket = Socket;
		Connection->LastHeardSeconds = FPlatformTime::Seconds();
	}
}

void URoscCamServer::Receive()
{
	if (!Connection.IsValid())
	{
		return;
	}
	uint8 Buffer[16 * 1024];
	for (;;)
	{
		int32 Read = 0;
		if (!Connection->Socket->Recv(Buffer, sizeof(Buffer), Read))
		{
			// The device closed the connection, or it broke.
			CloseConnection();
			return;
		}
		if (Read == 0)
		{
			break;
		}
		Connection->LastHeardSeconds = FPlatformTime::Seconds();
		Connection->Reader.Add(TConstArrayView<uint8>(Buffer, Read));
	}
	Rosc::Cam::EMessage Type;
	TArray<uint8> Body;
	while (Connection.IsValid() && Connection->Reader.Next(Type, Body))
	{
		Handle(Type, Body);
	}
	if (Connection.IsValid() && Connection->Reader.IsBroken())
	{
		CloseConnection();
	}
}

void URoscCamServer::Handle(Rosc::Cam::EMessage Type, const TArray<uint8>& Body)
{
	using Rosc::Cam::EMessage;
	switch (Type)
	{
	case EMessage::Hello:
		HandleHello(Rosc::Cam::ToText(Body));
		break;
	case EMessage::Pair:
		HandlePair(Rosc::Cam::ToText(Body));
		break;
	case EMessage::Motion:
	{
		Rosc::Cam::FMotion Motion;
		if (Connection->bPaired && Rosc::Cam::ReadMotion(Body, Motion))
		{
			LiveLinkSource->Push(Connection->Tracking.ToCameraTransform(Motion));
			Connection->LastMotionSeconds = FPlatformTime::Seconds();
		}
		break;
	}
	case EMessage::Control:
		if (Connection->bPaired)
		{
			HandleControl(Rosc::Cam::ToText(Body));
		}
		break;
	default:
		// Only the editor sends the other messages; a newer app's extras are let pass.
		break;
	}
}

void URoscCamServer::HandleHello(const FString& Json)
{
	const TSharedPtr<FJsonObject> Hello = ParseJson(Json);
	const TSharedRef<FJsonObject> Welcome = MakeShared<FJsonObject>();
	Welcome->SetNumberField(TEXT("protocol"), Rosc::Cam::ProtocolVersion);
	Welcome->SetStringField(TEXT("editor"), GetEditorName());
	Send(Rosc::Cam::EMessage::Welcome, WriteJson(Welcome));

	int32 Protocol = 0;
	if (!Hello.IsValid() || !Hello->TryGetNumberField(TEXT("protocol"), Protocol) || Protocol != Rosc::Cam::ProtocolVersion)
	{
		Flush();
		CloseConnection();
		return;
	}
	if (Connection->bSaidHello)
	{
		return;
	}
	Connection->bSaidHello = true;
	Connection->DeviceName = CleanDeviceName(GetString(Hello, TEXT("device")));
	Connection->PairingCode = Rosc::Cam::MakePairingCode(Random);
}

void URoscCamServer::HandlePair(const FString& Json)
{
	if (!Connection->bSaidHello || Connection->bPaired)
	{
		return;
	}
	const TSharedPtr<FJsonObject> Pair = ParseJson(Json);
	const TSharedRef<FJsonObject> Answer = MakeShared<FJsonObject>();
	if (GetString(Pair, TEXT("code")) == Connection->PairingCode)
	{
		Connection->bPaired = true;
		Connection->PairingCode.Reset();
		LiveLinkSource->AddSubject(FName(*FString::Printf(TEXT("RoscCam: %s"), *Connection->DeviceName)));
		LastCatalogueJson.Reset();
		LastStateJson.Reset();
		Answer->SetBoolField(TEXT("paired"), true);
		Send(Rosc::Cam::EMessage::Paired, WriteJson(Answer));
		return;
	}
	++Connection->WrongCodes;
	const bool bLastTry = Connection->WrongCodes >= PairingTries;
	Answer->SetBoolField(TEXT("paired"), false);
	Answer->SetStringField(TEXT("reason"), bLastTry
		? FText::Format(LOCTEXT("TooManyCodes", "{0} wrong codes. Connect again for a new code."), FText::AsNumber(PairingTries)).ToString()
		: LOCTEXT("WrongCode", "That is not the code the editor shows. Look in the Grip tab's RoscCam section.").ToString());
	Send(Rosc::Cam::EMessage::Paired, WriteJson(Answer));
	if (bLastTry)
	{
		Flush();
		CloseConnection();
	}
}

void URoscCamServer::HandleControl(const FString& Json)
{
	const TSharedPtr<FJsonObject> Parsed = ParseJson(Json);
	const TSharedRef<FJsonObject> Control = Parsed.IsValid() ? Parsed.ToSharedRef() : MakeShared<FJsonObject>();
	const FString Action = GetString(Control, TEXT("action"));

	bool bOk = false;
	FText Message;
	if (!HandleTakeControl(Action, *Control, bOk, Message) && !HandleCameraControl(Action, *Control, bOk, Message)
		&& !HandleMotionControl(Action, *Control, bOk, Message) && !HandlePositionControl(Action, *Control, bOk, Message))
	{
		Message = FText::Format(LOCTEXT("UnknownControl", "This editor does not know the control \"{0}\". Update Rosc."), FText::FromString(Action));
	}

	const TSharedRef<FJsonObject> Result = MakeShared<FJsonObject>();
	Result->SetStringField(TEXT("action"), Action);
	Result->SetBoolField(TEXT("ok"), bOk);
	Result->SetStringField(TEXT("message"), Message.ToString());
	Send(Rosc::Cam::EMessage::Result, WriteJson(Result));
	// What the control changed reaches the device with its answer.
	LastStateJson.Reset();
}

bool URoscCamServer::HandleTakeControl(const FString& Action, const FJsonObject& Control, bool& bOk, FText& Message)
{
	URoscOperatingSubsystem* Operating = URoscOperatingSubsystem::Get();
	ACineCameraActor* const TheCamera = Camera.Get();
	const bool bOperatingThis = IsOperatingThis();

	if (Action == TEXT("operate"))
	{
		ARoscRig* Rig = Rosc::GripEditing::FindRig(TheCamera);
		if (Rig == nullptr)
		{
			Message = LOCTEXT("NoRig", "The camera is not on a support. Put it on one in the Grip tab.");
		}
		else
		{
			bOk = Operating->StartOperating(Rig, GetSubjectName(), Message);
		}
	}
	else if (Action == TEXT("release"))
	{
		if (bOperatingThis)
		{
			Operating->StopOperating();
		}
		bOk = true;
	}
	else if (Action == TEXT("zero"))
	{
		bOk = bOperatingThis;
		if (bOk)
		{
			Operating->Zero();
		}
		else
		{
			Message = LOCTEXT("NotOperating", "Turn Operate on first.");
		}
	}
	else if (Action == TEXT("record"))
	{
		if (!bOperatingThis)
		{
			Message = LOCTEXT("NotOperating", "Turn Operate on first.");
		}
		else
		{
			bOk = Operating->IsRecording() || Operating->StartRecording(Message);
		}
	}
	else if (Action == TEXT("stop"))
	{
		if (Operating->IsRecording())
		{
			Operating->StopRecording();
		}
		bOk = true;
	}
	else if (Action == TEXT("bake"))
	{
		if (Operating->IsRecording())
		{
			Message = LOCTEXT("StillRecording", "Stop recording first.");
		}
		else if (const ULevelSequence* Sequence = Operating->BakeTake(Message))
		{
			bOk = true;
			Message = FText::Format(LOCTEXT("TakeBaked", "Take baked into {0}."), FText::FromString(Sequence->GetName()));
		}
	}
	else if (Action == TEXT("discard"))
	{
		Operating->DiscardTake();
		bOk = true;
	}
	else if (Action == TEXT("rack"))
	{
		const URoscCameraPackageComponent* Component = URoscCameraPackageComponent::Find(TheCamera);
		int32 Mark = 0;
		if (ReadIndex(Control, TEXT("mark"), Component != nullptr ? Component->FocusMarks.Num() : 0, Mark, Message))
		{
			if (const ULevelSequence* Sequence = Rosc::FocusEditing::RackToFocusMark(TheCamera, Mark, Message))
			{
				bOk = true;
				Message = FText::Format(LOCTEXT("RackBaked", "Rack to mark {0} baked into {1}."), FText::AsNumber(Mark + 1), FText::FromString(Sequence->GetName()));
			}
		}
	}
	else
	{
		return false;
	}
	return true;
}

bool URoscCamServer::HandleCameraControl(const FString& Action, const FJsonObject& Control, bool& bOk, FText& Message)
{
	URoscOperatingSubsystem* Operating = URoscOperatingSubsystem::Get();
	ACineCameraActor* const TheCamera = Camera.Get();
	URoscCameraPackageComponent* Component = URoscCameraPackageComponent::Find(TheCamera);
	const FRoscCameraDatabase& Database = FRoscCameraDatabase::Get();
	const FRoscLensKit* Kit = Component != nullptr ? Database.FindLensKit(Component->Package.LensKitId) : nullptr;
	FString Id;

	if (Action == TEXT("camera"))
	{
		const TArray<ACineCameraActor*> Cameras = GetLevelCameras();
		int32 Index = 0;
		if (ReadIndex(Control, TEXT("index"), Cameras.Num(), Index, Message))
		{
			if (IsOperatingThis())
			{
				Operating->StopOperating();
			}
			Camera = Cameras[Index];
			// As the panel's camera picker does: the camera selected in the level is the panel's.
			FRoscCameraTarget().SetCamera(Cameras[Index]);
			bOk = true;
		}
	}
	else if (Action == TEXT("body"))
	{
		if (ReadId(Control, Id, Message))
		{
			if (const FRoscCameraBody* Body = Database.FindBody(Id))
			{
				bOk = EditPackage(Component, LOCTEXT("ChangeBody", "Change Camera Body"), [Body](FRoscCameraPackage& Package) { Package.SelectBody(*Body); }, Message);
			}
			else
			{
				Message = LOCTEXT("NotOnList", "That is not on the list any more. Choose again.");
			}
		}
	}
	else if (Action == TEXT("kit"))
	{
		if (ReadId(Control, Id, Message))
		{
			if (const FRoscLensKit* NewKit = Database.FindLensKit(Id))
			{
				bOk = EditPackage(Component, LOCTEXT("ChangeKit", "Change Lens Kit"), [NewKit](FRoscCameraPackage& Package) { Package.SelectLensKit(*NewKit); }, Message);
			}
			else
			{
				Message = LOCTEXT("NotOnList", "That is not on the list any more. Choose again.");
			}
		}
	}
	else if (Action == TEXT("lens"))
	{
		int32 LensIndex = INDEX_NONE;
		double Step = 0.0;
		if (Kit == nullptr)
		{
			Message = LOCTEXT("NoKit", "The camera has no lens kit. Choose one in the Camera tab.");
		}
		else if (Control.HasField(TEXT("index")))
		{
			ReadIndex(Control, TEXT("index"), Kit->Lenses.Num(), LensIndex, Message);
		}
		else if (!Control.TryGetNumberField(TEXT("step"), Step))
		{
			Message = MissingField(TEXT("step"));
		}
		else if (Step != 1.0 && Step != -1.0)
		{
			Message = LOCTEXT("LensStep", "A lens step is 1 or -1. Update RoscCam.");
		}
		else if (!Kit->Lenses.IsValidIndex(Component->Package.LensIndex + static_cast<int32>(Step)))
		{
			Message = Step < 0.0 ? LOCTEXT("FirstLens", "This is the first lens of the kit.") : LOCTEXT("LastLens", "This is the last lens of the kit.");
		}
		else
		{
			LensIndex = Component->Package.LensIndex + static_cast<int32>(Step);
		}
		if (LensIndex != INDEX_NONE)
		{
			bOk = EditPackage(Component, LOCTEXT("ChangeLens", "Change Lens"), [Kit, LensIndex](FRoscCameraPackage& Package) { Package.SelectLens(*Kit, LensIndex); }, Message);
		}
	}
	else if (Action == TEXT("zoom"))
	{
		const FRoscLens* Lens = Kit != nullptr && Kit->Lenses.IsValidIndex(Component->Package.LensIndex) ? &Kit->Lenses[Component->Package.LensIndex] : nullptr;
		double Millimetres = 0.0;
		if (Lens == nullptr || !Lens->IsZoom())
		{
			Message = LOCTEXT("NotZoom", "The lens on the camera is a prime: it does not zoom. Choose a zoom lens.");
		}
		else if (ReadNumber(Control, TEXT("mm"), Lens->FocalLengthMm, Lens->MaxFocalLengthMm, Millimetres, Message))
		{
			bOk = EditPackage(Component, LOCTEXT("ZoomTransaction", "Zoom"), [Millimetres](FRoscCameraPackage& Package) { Package.FocalLengthMm = static_cast<float>(Millimetres); }, Message);
		}
	}
	else if (Action == TEXT("support"))
	{
		if (ReadId(Control, Id, Message))
		{
			// The empty id is No support.
			const FRoscRigPreset* Preset = Rosc::Rig::FindPreset(Id);
			if (!Id.IsEmpty() && Preset == nullptr)
			{
				Message = LOCTEXT("NotOnList", "That is not on the list any more. Choose again.");
			}
			else
			{
				if (IsOperatingThis())
				{
					Operating->StopOperating();
				}
				if (Preset != nullptr)
				{
					bOk = Rosc::GripEditing::PutCameraOnRig(TheCamera, *Preset) != nullptr;
				}
				else
				{
					Rosc::GripEditing::TakeCameraOffRig(TheCamera);
					bOk = true;
				}
			}
		}
	}
	else
	{
		return false;
	}
	return true;
}

bool URoscCamServer::HandleMotionControl(const FString& Action, const FJsonObject& Control, bool& bOk, FText& Message)
{
	URoscOperatingSubsystem* Operating = URoscOperatingSubsystem::Get();
	ARoscRig* Rig = Rosc::GripEditing::FindRig(Camera.Get());
	// The take's processing only changes how the take will be baked, so, as in the Grip tab, it is not an undo step.
	const auto EditProcessing = [Operating, &bOk](TFunctionRef<void(FRoscTakeProcessing&)> Edit)
	{
		FRoscTakeProcessing Processing = Operating->GetProcessing();
		Edit(Processing);
		Operating->SetProcessing(Processing);
		bOk = true;
	};
	// The operator's settings are the rig's, each changed as one undo step as in the Grip tab.
	const auto EditOperator = [Operating, Rig, &bOk, &Message](const FText& Description, TFunctionRef<void(FRoscOperator&)> Edit, bool bNeedsOperator)
	{
		if (Rig == nullptr)
		{
			Message = LOCTEXT("NoRig", "The camera is not on a support. Put it on one in the Grip tab.");
		}
		else if (bNeedsOperator && Rig->Operator.Style == ERoscOperatorStyle::LockedOff)
		{
			// The Grip tab greys these out for a locked-off camera.
			Message = LOCTEXT("LockedOff", "A locked-off camera has no operator. Choose another style first.");
		}
		else
		{
			Operating->EditOperatedRig(Rig, Description, [Rig, &Description, &Edit]
			{
				Rosc::GripEditing::EditRig(Rig, Description, [&Edit](ARoscRig& Edited) { Edit(Edited.Operator); });
			});
			bOk = true;
		}
	};
	double Number = 0.0;
	int32 Index = 0;

	if (Action == TEXT("damping"))
	{
		if (ReadNumber(Control, TEXT("percent"), 0.0, 100.0, Number, Message))
		{
			Operating->SetDamping(Number / 100.0);
			bOk = true;
		}
	}
	else if (Action == TEXT("scale"))
	{
		if (ReadNumber(Control, TEXT("factor"), Rosc::Take::MinDeviceScale, Rosc::Take::MaxDeviceScale, Number, Message))
		{
			Operating->SetScale(Number);
			bOk = true;
		}
	}
	else if (Action == TEXT("smoothing"))
	{
		if (ReadIndex(Control, TEXT("level"), static_cast<int32>(UE_ARRAY_COUNT(Smoothings)), Index, Message))
		{
			EditProcessing([Index](FRoscTakeProcessing& Processing) { Processing.Smoothing = Smoothings[Index]; });
		}
	}
	else if (Action == TEXT("stabilise"))
	{
		if (ReadNumber(Control, TEXT("percent"), 0.0, 100.0, Number, Message))
		{
			EditProcessing([Number](FRoscTakeProcessing& Processing) { Processing.Stabilise = Number / 100.0; });
		}
	}
	else if (Action == TEXT("lock"))
	{
		const TMap<FString, bool FRoscTakeProcessing::*> Locks = {
			{ TEXT("pan"), &FRoscTakeProcessing::bLockPan }, { TEXT("tilt"), &FRoscTakeProcessing::bLockTilt },
			{ TEXT("roll"), &FRoscTakeProcessing::bLockRoll }, { TEXT("position"), &FRoscTakeProcessing::bLockPosition } };
		FString Axis;
		bool bOn = false;
		if (!Control.TryGetStringField(TEXT("axis"), Axis))
		{
			Message = MissingField(TEXT("axis"));
		}
		else if (!Control.TryGetBoolField(TEXT("on"), bOn))
		{
			Message = MissingField(TEXT("on"));
		}
		else if (bool FRoscTakeProcessing::* const* Lock = Locks.Find(Axis))
		{
			EditProcessing([Lock, bOn](FRoscTakeProcessing& Processing) { Processing.**Lock = bOn; });
		}
		else
		{
			Message = LOCTEXT("NoSuchLock", "The take locks the pan, the tilt, the roll or the position, nothing else. Update RoscCam.");
		}
	}
	else if (Action == TEXT("style"))
	{
		const TArray<ERoscOperatorStyle> Styles = GetStyles();
		if (ReadIndex(Control, TEXT("index"), Styles.Num(), Index, Message))
		{
			const ERoscOperatorStyle Style = Styles[Index];
			EditOperator(LOCTEXT("ChangeOperator", "Change Operator"), [Style](FRoscOperator& Operator) { Operator.Style = Style; }, false);
		}
	}
	else if (Action == TEXT("intensity"))
	{
		if (ReadNumber(Control, TEXT("percent"), 0.0, 200.0, Number, Message))
		{
			EditOperator(LOCTEXT("ChangeIntensity", "Change Operator Intensity"), [Number](FRoscOperator& Operator) { Operator.Intensity = static_cast<float>(Number / 100.0); }, true);
		}
	}
	else if (Action == TEXT("take"))
	{
		// The Grip tab's Take goes from 1 to 999.
		if (ReadNumber(Control, TEXT("number"), 1.0, 999.0, Number, Message))
		{
			if (Number != FMath::RoundToDouble(Number))
			{
				Message = LOCTEXT("WholeTake", "A take is a whole number.");
			}
			else
			{
				EditOperator(LOCTEXT("ChangeTake", "Change Take"), [Number](FRoscOperator& Operator) { Operator.Seed = static_cast<int32>(Number); }, true);
			}
		}
	}
	else
	{
		return false;
	}
	return true;
}

bool URoscCamServer::HandlePositionControl(const FString& Action, const FJsonObject& Control, bool& bOk, FText& Message)
{
	static const TSet<FString> Actions = { TEXT("markPosition"), TEXT("remarkPosition"), TEXT("removePosition"), TEXT("goToPosition"), TEXT("moveTiming"), TEXT("bakeMove") };
	if (!Actions.Contains(Action))
	{
		return false;
	}
	URoscOperatingSubsystem* Operating = URoscOperatingSubsystem::Get();
	ARoscRig* Rig = Rosc::GripEditing::FindRig(Camera.Get());
	int32 Index = 0;
	if (Rig == nullptr)
	{
		Message = LOCTEXT("NoRig", "The camera is not on a support. Put it on one in the Grip tab.");
	}
	else if (Action == TEXT("markPosition"))
	{
		// While operated, the rig is where the device holds it.
		Operating->EditOperatedRig(Rig, LOCTEXT("MarkPosition", "Mark Position"), [Rig] { Rosc::GripEditing::AddMark(Rig); });
		bOk = true;
	}
	else if (Action == TEXT("bakeMove"))
	{
		if (const ULevelSequence* Sequence = Rosc::GripEditing::BakeMoveToSequencer(Rig, Message))
		{
			bOk = true;
			Message = FText::Format(LOCTEXT("MoveBaked", "Move baked into {0}."), FText::FromString(Sequence->GetName()));
		}
	}
	else if (ReadIndex(Control, TEXT("index"), Rig->Marks.Num(), Index, Message))
	{
		if (Action == TEXT("remarkPosition"))
		{
			Operating->EditOperatedRig(Rig, LOCTEXT("RemarkPosition", "Move Mark Here"), [Rig, Index] { Rosc::GripEditing::UpdateMark(Rig, Index); });
			bOk = true;
		}
		else if (Action == TEXT("removePosition"))
		{
			Operating->EditOperatedRig(Rig, LOCTEXT("RemovePosition", "Remove Mark"), [Rig, Index] { Rosc::GripEditing::RemoveMark(Rig, Index); });
			bOk = true;
		}
		else if (Action == TEXT("goToPosition"))
		{
			Operating->EditOperatedRig(Rig, LOCTEXT("GoToPosition", "Go to Mark"), [Rig, Index] { Rosc::GripEditing::GoToMark(Rig, Index); });
			if (Operating->GetOperatedRig() == Rig)
			{
				// The device's hold now is the mark, so the operator carries on from it without a jump.
				Operating->Zero();
			}
			bOk = true;
		}
		else
		{
			bOk = SetMoveTiming(*Operating, *Rig, Index, Control, Message);
		}
	}
	return true;
}

bool URoscCamServer::IsOperatingThis() const
{
	const URoscOperatingSubsystem* Operating = URoscOperatingSubsystem::Get();
	return Operating->IsOperating() && Operating->GetDevice() == GetSubjectName();
}

void URoscCamServer::SendCatalogue()
{
	const FString Json = MakeCatalogueJson();
	if (Json != LastCatalogueJson)
	{
		Send(Rosc::Cam::EMessage::Catalogue, Json);
		LastCatalogueJson = Json;
	}
}

FString URoscCamServer::MakeCatalogueJson() const
{
	const TSharedRef<FJsonObject> Catalogue = MakeShared<FJsonObject>();
	TArray<FString> Cameras;
	for (const ACineCameraActor* LevelCamera : GetLevelCameras())
	{
		Cameras.Add(LevelCamera->GetActorLabel());
	}
	Catalogue->SetArrayField(TEXT("cameras"), ToJsonStrings(Cameras));

	const FRoscCameraDatabase& Database = FRoscCameraDatabase::Get();
	TArray<TSharedPtr<FJsonValue>> Bodies;
	for (const FRoscCameraBody& Body : Database.GetBodies())
	{
		Bodies.Add(ToJsonChoice(Body.Id, Body.GetDisplayName()));
	}
	Catalogue->SetArrayField(TEXT("bodies"), Bodies);
	TArray<TSharedPtr<FJsonValue>> Kits;
	for (const FRoscLensKit* Kit : GetLensKits())
	{
		Kits.Add(ToJsonChoice(Kit->Id, Kit->GetDisplayName()));
	}
	Catalogue->SetArrayField(TEXT("kits"), Kits);

	TArray<FString> Lenses;
	const URoscCameraPackageComponent* Component = URoscCameraPackageComponent::Find(Camera.Get());
	if (const FRoscLensKit* Kit = Component != nullptr ? Database.FindLensKit(Component->Package.LensKitId) : nullptr)
	{
		for (const FRoscLens& Lens : Kit->Lenses)
		{
			Lenses.Add(Lens.GetDisplayName());
		}
	}
	Catalogue->SetArrayField(TEXT("lenses"), ToJsonStrings(Lenses));

	TArray<TSharedPtr<FJsonValue>> Supports;
	Supports.Add(ToJsonChoice(FString(), LOCTEXT("NoSupport", "No support").ToString()));
	for (const FRoscRigPreset& Preset : Rosc::Rig::GetPresets())
	{
		Supports.Add(ToJsonChoice(Preset.Id, Preset.Name.ToString()));
	}
	Catalogue->SetArrayField(TEXT("supports"), Supports);

	TArray<FString> SmoothingNames;
	for (const ERoscTakeSmoothing Smoothing : Smoothings)
	{
		SmoothingNames.Add(Rosc::Take::GetSmoothingName(Smoothing).ToString());
	}
	Catalogue->SetArrayField(TEXT("smoothings"), ToJsonStrings(SmoothingNames));
	TArray<FString> StyleNames;
	for (const ERoscOperatorStyle Style : GetStyles())
	{
		StyleNames.Add(Rosc::Operator::GetStyleName(Style).ToString());
	}
	Catalogue->SetArrayField(TEXT("styles"), ToJsonStrings(StyleNames));
	return WriteJson(Catalogue);
}

FString URoscCamServer::MakeStateJson() const
{
	const ACineCameraActor* TheCamera = Camera.Get();
	const UCineCameraComponent* Lens = TheCamera->GetCineCameraComponent();
	const URoscOperatingSubsystem* Operating = URoscOperatingSubsystem::Get();
	const ERoscDistanceUnits Units = URoscEditorSettings::GetDistanceUnits();
	const ARoscRig* Rig = Rosc::GripEditing::FindRig(TheCamera);
	const bool bOperatingThis = IsOperatingThis();

	const TSharedRef<FJsonObject> State = MakeShared<FJsonObject>();
	State->SetStringField(TEXT("camera"), TheCamera->GetActorLabel());
	FText Support = LOCTEXT("NoSupport", "No support");
	if (Rig != nullptr)
	{
		const FRoscRigSpec Spec = Rig->GetSpec();
		const FRoscRigPreset* Preset = Rosc::Rig::FindPreset(Spec.PresetId);
		Support = Preset != nullptr ? Preset->Name : Rosc::Rig::GetTypeName(Spec.Type);
	}
	State->SetStringField(TEXT("support"), Support.ToString());
	State->SetBoolField(TEXT("operating"), bOperatingThis);
	State->SetBoolField(TEXT("live"), bOperatingThis && Operating->IsDeviceLive());
	State->SetBoolField(TEXT("recording"), bOperatingThis && Operating->IsRecording());
	// Whole tenths, so the state changes ten times a second while recording and no more.
	State->SetNumberField(TEXT("takeSeconds"), FMath::RoundToDouble(Operating->GetTakeSeconds() * 10.0) / 10.0);
	const bool bTakeOfThis = Operating->HasTake() && Operating->GetTakeRig() == Rig;
	State->SetBoolField(TEXT("hasTake"), bTakeOfThis);

	const URoscCameraPackageComponent* Component = URoscCameraPackageComponent::Find(TheCamera);
	const FRoscLensKit* Kit = Component != nullptr ? FRoscCameraDatabase::Get().FindLensKit(Component->Package.LensKitId) : nullptr;
	const FString LensName = Kit != nullptr && Kit->Lenses.IsValidIndex(Component->Package.LensIndex)
		? Kit->Lenses[Component->Package.LensIndex].GetDisplayName()
		: FText::Format(LOCTEXT("FocalLength", "{0} mm"), Rosc::Units::FormatNumber(Lens->CurrentFocalLength, 0)).ToString();
	State->SetStringField(TEXT("lens"), LensName);
	State->SetStringField(TEXT("tStop"), FText::Format(LOCTEXT("TStop", "T{0}"), Rosc::Units::FormatNumber(Lens->CurrentAperture, 1)).ToString());
	State->SetStringField(TEXT("focus"), Rosc::Units::FormatDistance(Lens->CurrentFocusDistance * 10.0, Units).ToString());
	State->SetNumberField(TEXT("aspect"), Component != nullptr ? Component->Package.DeliveryAspect : 0.0);

	TArray<FString> Marks;
	if (Component != nullptr)
	{
		for (int32 Index = 0; Index < Component->FocusMarks.Num(); ++Index)
		{
			Marks.Add(FText::Format(LOCTEXT("Mark", "Mark {0}: {1}"), FText::AsNumber(Index + 1),
				Rosc::Units::FormatDistance(Rosc::FocusEditing::GetFocusMarkDistance(TheCamera, Index) * 10.0, Units)).ToString());
		}
	}
	State->SetArrayField(TEXT("marks"), ToJsonStrings(Marks));

	TArray<FString> Warnings;
	if (bTakeOfThis)
	{
		for (const FRoscMoveFinding& Finding : Operating->GetTakeFindings())
		{
			Warnings.Add(Rosc::Take::Describe(Finding, Rig->GetSpec().Type, Units).ToString());
		}
	}
	State->SetArrayField(TEXT("warnings"), ToJsonStrings(Warnings));

	// What is chosen, as indices and ids into the Catalogue.
	const auto Percent = [](double Fraction) { return FMath::RoundToDouble(Fraction * 100.0); };
	State->SetNumberField(TEXT("cameraIndex"), GetLevelCameras().IndexOfByKey(TheCamera));
	State->SetStringField(TEXT("bodyId"), Component != nullptr ? Component->Package.BodyId : FString());
	State->SetStringField(TEXT("kitId"), Component != nullptr ? Component->Package.LensKitId : FString());
	const bool bHasLens = Kit != nullptr && Kit->Lenses.IsValidIndex(Component->Package.LensIndex);
	State->SetNumberField(TEXT("lensIndex"), bHasLens ? Component->Package.LensIndex : INDEX_NONE);
	if (bHasLens && Kit->Lenses[Component->Package.LensIndex].IsZoom())
	{
		const FRoscLens& Zoom = Kit->Lenses[Component->Package.LensIndex];
		const TSharedRef<FJsonObject> Range = MakeShared<FJsonObject>();
		Range->SetNumberField(TEXT("widest"), Zoom.FocalLengthMm);
		Range->SetNumberField(TEXT("longest"), Zoom.MaxFocalLengthMm);
		Range->SetNumberField(TEXT("now"), Component->Package.FocalLengthMm);
		State->SetObjectField(TEXT("zoom"), Range);
	}
	State->SetStringField(TEXT("supportId"), Rig != nullptr ? Rig->GetSpec().PresetId : FString());

	const FRoscTakeProcessing& Processing = Operating->GetProcessing();
	State->SetNumberField(TEXT("damping"), Percent(Operating->GetDamping()));
	State->SetNumberField(TEXT("scale"), Operating->GetScale());
	State->SetNumberField(TEXT("smoothing"), static_cast<int32>(Processing.Smoothing));
	State->SetNumberField(TEXT("stabilise"), Percent(Processing.Stabilise));
	const TSharedRef<FJsonObject> Locks = MakeShared<FJsonObject>();
	Locks->SetBoolField(TEXT("pan"), Processing.bLockPan);
	Locks->SetBoolField(TEXT("tilt"), Processing.bLockTilt);
	Locks->SetBoolField(TEXT("roll"), Processing.bLockRoll);
	Locks->SetBoolField(TEXT("position"), Processing.bLockPosition);
	State->SetObjectField(TEXT("locks"), Locks);
	State->SetNumberField(TEXT("style"), Rig != nullptr ? GetStyles().Find(Rig->Operator.Style) : INDEX_NONE);
	State->SetNumberField(TEXT("intensity"), Rig != nullptr ? Percent(Rig->Operator.Intensity) : 0.0);
	State->SetNumberField(TEXT("take"), Rig != nullptr ? Rig->Operator.Seed : 0);

	TArray<TSharedPtr<FJsonValue>> Positions;
	for (int32 Index = 0; Rig != nullptr && Index < Rig->Marks.Num(); ++Index)
	{
		const FRoscMoveTiming& Arrival = Rig->Marks[Index].Arrival;
		const TSharedRef<FJsonObject> Position = MakeShared<FJsonObject>();
		Position->SetStringField(TEXT("label"), FText::Format(LOCTEXT("Position", "Mark {0}"), FText::AsNumber(Index + 1)).ToString());
		Position->SetNumberField(TEXT("seconds"), FMath::RoundToDouble(Arrival.DurationSeconds * 100.0) / 100.0);
		Position->SetNumberField(TEXT("easeIn"), Percent(Arrival.EaseInFraction));
		Position->SetNumberField(TEXT("easeOut"), Percent(Arrival.EaseOutFraction));
		Positions.Add(MakeShared<FJsonValueObject>(Position));
	}
	State->SetArrayField(TEXT("positions"), Positions);
	return WriteJson(State);
}

void URoscCamServer::SendState()
{
	const double Now = FPlatformTime::Seconds();
	const FString Json = MakeStateJson();
	if (Json == LastStateJson && Now < NextStateSeconds)
	{
		return;
	}
	Send(Rosc::Cam::EMessage::State, Json);
	LastStateJson = Json;
	NextStateSeconds = Now + StateInterval;
}

void URoscCamServer::SendPicture()
{
	// A frame waits while the last is still going out: on a slow network the device gets fewer
	// frames, not older ones.
	TArray<uint8> Jpeg;
	if (Connection->Out.IsEmpty() && Picture->TakeFrame(Jpeg))
	{
		Rosc::Cam::AppendMessage(Connection->Out, Rosc::Cam::EMessage::Picture, Jpeg);
	}
}

void URoscCamServer::Announce()
{
	if (AnnounceSocket == nullptr)
	{
		return;
	}
	const TSharedRef<FJsonObject> Announcement = MakeShared<FJsonObject>();
	Announcement->SetNumberField(TEXT("rosccam"), Rosc::Cam::ProtocolVersion);
	Announcement->SetStringField(TEXT("name"), FPlatformProcess::ComputerName());
	Announcement->SetNumberField(TEXT("port"), Rosc::Cam::ServerPort);
	const FTCHARToUTF8 Utf8(*WriteJson(Announcement));
	const TSharedRef<FInternetAddr> Everyone = GetSockets()->CreateInternetAddr();
	Everyone->SetBroadcastAddress();
	Everyone->SetPort(Rosc::Cam::DiscoveryPort);
	int32 Sent = 0;
	AnnounceSocket->SendTo(reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length(), Sent, *Everyone);
}

void URoscCamServer::Send(Rosc::Cam::EMessage Type, const FString& Json)
{
	if (Connection.IsValid())
	{
		Rosc::Cam::AppendMessage(Connection->Out, Type, Json);
	}
}

void URoscCamServer::Flush()
{
	while (Connection.IsValid() && !Connection->Out.IsEmpty())
	{
		int32 Sent = 0;
		if (!Connection->Socket->Send(Connection->Out.GetData(), Connection->Out.Num(), Sent))
		{
			if (GetSockets()->GetLastErrorCode() != SE_EWOULDBLOCK)
			{
				CloseConnection();
			}
			return;
		}
		Connection->Out.RemoveAt(0, Sent, EAllowShrinking::No);
		if (Sent == 0)
		{
			return;
		}
	}
}

void URoscCamServer::CloseConnection()
{
	if (!Connection.IsValid())
	{
		return;
	}
	if (Connection->bPaired && LiveLinkSource.IsValid())
	{
		// A device that pairs again under the same name comes back as the same subject, so Operate
		// picks it up where it was.
		LiveLinkSource->RemoveSubject();
	}
	DestroySocket(Connection->Socket);
	Connection.Reset();
	Picture.Reset();
	LastCatalogueJson.Reset();
	LastStateJson.Reset();
}

#undef LOCTEXT_NAMESPACE
