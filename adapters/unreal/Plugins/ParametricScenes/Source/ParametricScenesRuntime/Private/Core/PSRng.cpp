// Port of packages/core/src/rng.ts - keep in sync.
#include "Core/PSRng.h"
#include <cstdio>
#include <cstdlib>

// JS String(number): integers without fraction, otherwise shortest round-trip decimal. Nothing to tune.
FString FPSKey::NumberToString(double Value)
{
	if (FMath::IsFinite(Value) && Value == FMath::FloorToDouble(Value) && FMath::Abs(Value) < 1e21)
	{
		// Integer-valued: print without ".0". int64 covers every key used in scenes.
		if (FMath::Abs(Value) < 9.0e18) return FString::Printf(TEXT("%lld"), static_cast<long long>(Value));
	}
	// Shortest %.{n}g that parses back to the same double (best effort for fractional keys).
	char Buf[48];
	for (int32 Prec = 1; Prec <= 17; Prec++)
	{
		std::snprintf(Buf, sizeof(Buf), "%.*g", Prec, Value);
		if (std::strtod(Buf, nullptr) == Value) break;
	}
	return FString(UTF8_TO_TCHAR(Buf));
}

namespace
{
	// Core of hashKeys: iterates keys in order. h*31 stays below 2^63 so int64 gives the same value as JS doubles.
	uint32 HashRange(const FPSKey* Keys, int32 Num)
	{
		int64 H = 20261126;
		for (int32 K = 0; K < Num; K++)
		{
			const FString& S = Keys[K].Text;
			for (int32 I = 0; I < S.Len(); I++)
			{
				H = (H * 31 + static_cast<int64>(static_cast<uint16>(S[I]))) % 2147483647;
			}
			H = (H * 31 + 7) % 2147483647;
		}
		return static_cast<uint32>(H);
	}
}

// Hashes keys (strings/numbers) into a 32-bit seed. Tunable: initial value 20261126 (must match all ports).
uint32 PSHashKeys(std::initializer_list<FPSKey> Keys)
{
	return HashRange(Keys.begin(), static_cast<int32>(Keys.size()));
}

// Same as above for a TArray of keys. Nothing to tune.
uint32 PSHashKeys(const TArray<FPSKey>& Keys)
{
	return HashRange(Keys.GetData(), Keys.Num());
}

// Seeds sfc32 with the constants from rng.ts and skips 12 outputs. Tunable: nothing (changing breaks parity).
FPSRng::FPSRng(uint32 Seed)
	: A(0x9e3779b9u), B(0x243f6a88u), C(0xb7e15162u), D(Seed)
{
	for (int32 I = 0; I < 12; I++) Next();
}

// Stream from keys. Nothing to tune.
FPSRng FPSRng::Of(std::initializer_list<FPSKey> Keys)
{
	return FPSRng(PSHashKeys(Keys));
}

// Stream from a key array. Nothing to tune.
FPSRng FPSRng::Of(const TArray<FPSKey>& Keys)
{
	return FPSRng(PSHashKeys(Keys));
}

// sfc32 step in uint32 arithmetic, result t / 2^32 in [0,1). Nothing to tune.
double FPSRng::Next()
{
	const uint32 T = A + B + D;      // ((a + b) >>> 0) + d, all mod 2^32
	D = D + 1u;
	A = B ^ (B >> 9);
	B = C + (C << 3);
	C = (C << 21) | (C >> 11);
	C = C + T;
	return static_cast<double>(T) / 4294967296.0;
}

// a + (b - a) * next(). Nothing to tune.
double FPSRng::Range(double InA, double InB)
{
	return InA + (InB - InA) * Next();
}

// next() < p. Nothing to tune.
bool FPSRng::Chance(double P)
{
	return Next() < P;
}
