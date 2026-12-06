// Copyright 2026 Fiavaion
// SPDX-License-Identifier: Apache-2.0

#pragma once

#include "CoreMinimal.h"
#include "Math/RandomStream.h"

/**
 * The RoscCam protocol (ADR-014, docs/rosccam-protocol.md): the messages between the RoscCam app
 * on a phone or tablet and the editor, and the turn from the device's motion to a camera's.
 */
namespace Rosc::Cam
{
	inline constexpr int32 ProtocolVersion = 2;
	inline constexpr int32 DiscoveryPort = 47820;
	inline constexpr int32 ServerPort = 47821;
	/** A message longer than this closes the connection. */
	inline constexpr int32 MaxMessageBytes = 8 * 1024 * 1024;
	/** The size of a Motion message's body. */
	inline constexpr int32 MotionBytes = 40;

	enum class EMessage : uint8
	{
		Hello = 0x01,
		Welcome = 0x02,
		Pair = 0x03,
		Paired = 0x04,
		Picture = 0x10,
		Motion = 0x20,
		Control = 0x30,
		State = 0x31,
		Result = 0x32,
		Catalogue = 0x33,
	};

	/** Adds one message to a buffer to send: its length, its type and its body. */
	ROSCCORE_API void AppendMessage(TArray<uint8>& Out, EMessage Type, TConstArrayView<uint8> Body);

	/** The same with a text body, sent as UTF-8. */
	ROSCCORE_API void AppendMessage(TArray<uint8>& Out, EMessage Type, const FString& Text);

	/** Takes in bytes as they arrive, in pieces of any size, and hands back whole messages. */
	class ROSCCORE_API FMessageReader
	{
	public:
		void Add(TConstArrayView<uint8> Bytes);

		/** The next whole message, if one has arrived. False when none has, or the stream is broken. */
		bool Next(EMessage& OutType, TArray<uint8>& OutBody);

		/** True when a message was too long or empty: the connection is to be closed. */
		bool IsBroken() const { return bBroken; }

	private:
		TArray<uint8> Pending;
		bool bBroken = false;
	};

	/** UTF-8 bytes as text. */
	ROSCCORE_API FString ToText(TConstArrayView<uint8> Utf8);

	/** One reading of the device. */
	struct FMotion
	{
		/** The device's clock, in seconds. */
		double Seconds = 0.0;
		/** The device's rotation in its world frame: right-handed, z up. */
		FQuat Rotation = FQuat::Identity;
		/** The device's position in its world frame, in metres. */
		FVector Position = FVector::ZeroVector;
		bool bPositionTracked = false;
	};

	ROSCCORE_API TArray<uint8> WriteMotion(const FMotion& Motion);

	/** False when the body is not a Motion message's. */
	ROSCCORE_API bool ReadMotion(TConstArrayView<uint8> Body, FMotion& OutMotion);

	/**
	 * Where a camera held as the device is would be, and which way it would look, in Unreal's
	 * frame: the device held in landscape with its top to the left, looking out of its back.
	 * Unreal's frame is left-handed, so the device's x and y swap; positions turn into centimetres.
	 * Only changes from one reading to another mean anything: the device's heading is arbitrary.
	 */
	ROSCCORE_API FTransform ToCameraTransform(const FMotion& Motion);

	/**
	 * A paired device's readings turned into camera transforms one after another, its location kept
	 * steady when its AR tracking drops for a moment (a hand over its camera, a blank wall): while the
	 * position is not tracked, the device stays where it was last tracked, so the support keeps its
	 * place; when tracking returns, the device carries on from there, the difference between where AR
	 * now puts it and where it was held taken up as an offset, so there is no jump either way, also
	 * when AR comes back with its world somewhere else. A device never tracked is at the origin.
	 * One is started afresh for each pairing.
	 */
	class ROSCCORE_API FDeviceTracking
	{
	public:
		FTransform ToCameraTransform(const FMotion& Motion);

	private:
		/** The location given out last, in centimetres in Unreal's frame. */
		FVector LastLocation = FVector::ZeroVector;
		/** Added to the tracked location since tracking last returned. */
		FVector Offset = FVector::ZeroVector;
		bool bWasTracked = false;
	};

	/** A four-digit code for pairing a device, such as "4821". */
	ROSCCORE_API FString MakePairingCode(FRandomStream& Random);

	/**
	 * The addresses of this computer to offer a device, from what the network reports: the IPv4
	 * addresses of its adapters, those of them on a host-only network (the virtual switch of WSL or
	 * of a virtual machine, which no other device can reach), and the address the default route
	 * leaves from, or empty. Loopback, link-local and host-only addresses are left out, and the
	 * default route's comes first. When that leaves none, the adapters' are all offered.
	 */
	ROSCCORE_API TArray<FString> ChooseAddresses(TConstArrayView<FString> Adapters, TConstArrayView<FString> HostOnly, const FString& Route);
}
