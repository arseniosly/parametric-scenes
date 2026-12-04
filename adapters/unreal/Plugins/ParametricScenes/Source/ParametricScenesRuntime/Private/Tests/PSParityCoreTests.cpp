// Parity tests of the C++ core port (packages/core) against reference values.
// References were produced by running the TS logic (types stripped, logic unchanged) as plain JS in a
// browser (V8) - source tag "browser-js" in adapters/unreal/test/expected.json, section "core".
// Tolerance for floating-point values: kTol (1e-12). RNG/hash values must match exactly.
#include "Misc/AutomationTest.h"
#include "Core/PSCFrame.h"
#include "Core/PSRng.h"
#include "Core/PSEmitter.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace
{
	// Allowed absolute error for double comparisons. Tunable: tighten/loosen here.
	constexpr double kTol = 1e-12;

	// Compares an array of doubles against a reference with kTol; reports the first mismatch via the test.
	bool NearArray(FAutomationTestBase& T, const TCHAR* What, const TArray<double>& Actual, const double* Expected, int32 Num)
	{
		if (Actual.Num() != Num)
		{
			T.AddError(FString::Printf(TEXT("%s: expected %d values, got %d"), What, Num, Actual.Num()));
			return false;
		}
		bool bOk = true;
		for (int32 I = 0; I < Num; I++)
		{
			if (FMath::Abs(Actual[I] - Expected[I]) > kTol)
			{
				T.AddError(FString::Printf(TEXT("%s[%d]: expected %.17g, got %.17g"), What, I, Expected[I], Actual[I]));
				bOk = false;
			}
		}
		return bOk;
	}
}

// ParametricScenes.Parity.Rng: hashKeys and the first 8 values of Rng.of("Tree", 12). Exact match.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPSParityRngTest, "ParametricScenes.Parity.Rng",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FPSParityRngTest::RunTest(const FString& Parameters)
{
	TestEqual(TEXT("hashKeys(Tree,12)"), PSHashKeys({ "Tree", 12 }), 562962124u);
	TestEqual(TEXT("hashKeys(Walls)"), PSHashKeys({ "Walls" }), 1020711588u);
	TestEqual(TEXT("hashKeys(Floor,0,Stone)"), PSHashKeys({ "Floor", 0, "Stone" }), 469753568u);

	// t = next() * 2^32 as an integer: comparing the raw integers is an exact check of the sfc32 state.
	const uint32 Raw[8] = { 60441514u, 339749485u, 443474830u, 780157895u, 1323314156u, 2695411737u, 1848199616u, 4022420668u };
	const double Val[8] = {
		0.014072636608034372, 0.07910409127362072, 0.10325453011319041, 0.18164466484449804,
		0.30810808669775724, 0.6275744496379048, 0.4303175061941147, 0.9365427931770682 };
	FPSRng R = FPSRng::Of({ "Tree", 12 });
	for (int32 I = 0; I < 8; I++)
	{
		const double V = R.Next();
		TestEqual(*FString::Printf(TEXT("Rng.of(Tree,12) raw[%d]"), I), static_cast<uint32>(V * 4294967296.0), Raw[I]);
		TestTrue(*FString::Printf(TEXT("Rng.of(Tree,12) value[%d] exact (%.17g vs %.17g)"), I, V, Val[I]), V == Val[I]);
	}
	// Number key and its string form must hash the same (JS String(12) == "12").
	TestEqual(TEXT("hashKeys(12) == hashKeys(\"12\")"), PSHashKeys({ 12 }), PSHashKeys({ "12" }));
	return true;
}

// ParametricScenes.Parity.CFrame: angles, lookAt (two variants) and Emitter.sector (with/without frame).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPSParityCFrameTest, "ParametricScenes.Parity.CFrame",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FPSParityCFrameTest::RunTest(const FString& Parameters)
{
	const double Angles[12] = { 0, 0, 0, -0.1887625910013075, -0.4124537860303869, -0.8912073600614354, 0.9782855134451449, -0.15807879159894267, -0.13404681954446868, -0.08559286431614738, -0.8971582747964921, 0.4333369261237031 };
	NearArray(*this, TEXT("CF.angles(0.3,-1.1,2.0)"), FPSCFrame::Angles(0.3, -1.1, 2.0).ToArray(), Angles, 12);

	const double Look[12] = { 1, 2, 3, 0.8574929257125443, 0.16692446522239718, -0.4866642633922876, 0, 0.9459053029269173, 0.32444284226152503, 0.5144957554275266, -0.2782074420373286, 0.8111071056538126 };
	NearArray(*this, TEXT("CF.lookAt([1,2,3],[4,0,-2])"), FPSCFrame::LookAt(FVector(1, 2, 3), FVector(4, 0, -2)).ToArray(), Look, 12);

	const double LookUp[12] = { 0, 5, 0, 1, 0, 0, 0, 0, 1, 0, -1, 0 };
	NearArray(*this, TEXT("CF.lookAt([0,5,0],[0,0,0],[0,0,-1])"), FPSCFrame::LookAt(FVector(0, 5, 0), FVector(0, 0, 0), FVector(0, 0, -1)).ToArray(), LookUp, 12);

	// Emitter.sector(10, 14, 0.2, 0.6, 0, 3): block, size and frame.
	FPSEmitter E;
	const FPSStyle St;
	int32 I0 = E.Sector(10, 14, 0.2, 0.6, 0, 3, St);
	const double Sec[12] = { 11.052731928034621, 1.5, 4.673020107703806, -0.3894183423086505, 0, -0.9210609940028851, 0, 1, 0, 0.9210609940028851, 0, -0.3894183423086505 };
	const double SecSize[3] = { 5.562741262261714, 3, 4 };
	NearArray(*this, TEXT("sector cf"), E.Prims[I0].Cf, Sec, 12);
	NearArray(*this, TEXT("sector size"), TArray<double>{ E.Prims[I0].Size.X, E.Prims[I0].Size.Y, E.Prims[I0].Size.Z }, SecSize, 3);

	// Same with a parent frame: position (5,6,7), rotation Angles(0.3,-1.1,2.0).
	FPSCFrame Frame = FPSCFrame::Angles(0.3, -1.1, 2.0);
	Frame.P = FVector(5, 6, 7);
	int32 I1 = E.Sector(10, 14, 0.2, 0.6, 0, 3, St, &Frame);
	const double SecF[12] = { -1.8696529091249863, 15.949205858685437, 6.733219772752868, -0.7473487216432578, -0.4124537860303869, 0.5209143525066171, -0.504427619802929, -0.15807879159894267, -0.8488603371736542, 0.43246117124909617, -0.8971582747964921, -0.08991309874563384 };
	NearArray(*this, TEXT("sector cf (frame)"), E.Prims[I1].Cf, SecF, 12);
	NearArray(*this, TEXT("sector size (frame)"), TArray<double>{ E.Prims[I1].Size.X, E.Prims[I1].Size.Y, E.Prims[I1].Size.Z }, SecSize, 3);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
