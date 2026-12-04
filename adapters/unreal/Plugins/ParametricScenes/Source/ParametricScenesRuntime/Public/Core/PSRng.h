// Port of packages/core/src/rng.ts - keep in sync.
//
// Deterministic random numbers that give the same values in every engine. Every scene item draws
// from its own stream seeded by stable keys (group name, item index...). 32-bit integer math only.
#pragma once

#include "CoreMinimal.h"
#include <type_traits>
#include <initializer_list>

/**
 * One hash key: a string or a number (TS: `string | number`).
 * Numbers are converted like JS String(n): integers print as "12" (no ".0", no exponent below 1e21);
 * non-integers use the shortest decimal that round-trips. The scene only uses integers and strings,
 * so only those are guaranteed to match JS exactly; fractional keys are best-effort. Strings are hashed
 * by UTF-16 code unit (same as charCodeAt), which is what FString holds on Windows.
 */
struct PARAMETRICSCENESRUNTIME_API FPSKey
{
	FString Text;

	/** From an FString. */
	FPSKey(const FString& InText) : Text(InText) {}
	/** From a TEXT("...") literal. */
	FPSKey(const TCHAR* InText) : Text(InText) {}
	/** From a plain ASCII/UTF-8 literal, e.g. "Tree". */
	FPSKey(const char* InText) : Text(UTF8_TO_TCHAR(InText)) {}
	/** From any integer or floating-point number. */
	template <typename T, typename = std::enable_if_t<std::is_arithmetic_v<T>>>
	FPSKey(T Value) : Text(NumberToString(static_cast<double>(Value))) {}

	/** JS String(number) equivalent (see struct comment). */
	static FString NumberToString(double Value);
};

/** Hash any keys into a 32-bit seed (same algorithm as the Roblox kit's `reseed`). Seed base 20261126 can be changed only together with the TS/Luau code. */
PARAMETRICSCENESRUNTIME_API uint32 PSHashKeys(std::initializer_list<FPSKey> Keys);

/** Same, from an array of keys. */
PARAMETRICSCENESRUNTIME_API uint32 PSHashKeys(const TArray<FPSKey>& Keys);

/** Small fast PRNG (sfc32). Mirrors class Rng. */
struct PARAMETRICSCENESRUNTIME_API FPSRng
{
	/** Seeds the stream and discards the first 12 outputs (as the TS constructor). */
	explicit FPSRng(uint32 Seed = 1);

	/** Stream seeded by keys, e.g. FPSRng::Of({"Tree", 12}). */
	static FPSRng Of(std::initializer_list<FPSKey> Keys);

	/** Stream seeded by an array of keys. */
	static FPSRng Of(const TArray<FPSKey>& Keys);

	/** Uniform number in [0, 1). Advances the state: call order must match TS exactly. */
	double Next();

	/** Uniform number in [a, b). Consumes exactly one Next(). */
	double Range(double A, double B);

	/** True with probability p. Consumes exactly one Next(). */
	bool Chance(double P);

private:
	uint32 A, B, C, D;
};
