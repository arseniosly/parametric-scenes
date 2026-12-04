// Parity tests of the Well Sanctuary port (packages/scene-well) against adapters/unreal/test/expected.json.
// References come from the TS logic run as plain JS in a browser (V8). Part 1 covers the Floor, Walls, Gates groups.
#include "Misc/AutomationTest.h"
#include "Core/PSEmitter.h"
#include "Scenes/PSWellSanctuary.h"
#include "Tests/PSTestUtil.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace
{
	// Allowed absolute error of the partial checksum. Tunable (task: 1e-3; sin/cos of C++ and V8 can differ in the last bit).
	constexpr double kSumTol = 1e-3;
	// Allowed absolute error of single numbers of the first primitives. Tunable.
	constexpr double kPrimTol = 1e-9;

	// Same formula as packages/core/test/checksum.ts for one primitive; Index is 1-based and runs over ALL prims.
	double PrimChecksum(const FPSPrimitive& P, int32 Index)
	{
		double Sum = 0.0;
		for (int32 J = 0; J < 12; J++) Sum += P.Cf[J] * (((Index + J + 1) % 7) + 1);
		Sum += P.Size.X * 2.0 + P.Size.Y * 3.0 + P.Size.Z * 4.0;
		Sum += P.Color.X + P.Color.Y + P.Color.Z;
		return Sum;
	}

	// Reads a JSON array of numbers into doubles.
	void ReadNumbers(const TSharedPtr<FJsonObject>& O, const TCHAR* Field, TArray<double>& Out)
	{
		const TArray<TSharedPtr<FJsonValue>>* Arr = nullptr;
		if (O->TryGetArrayField(Field, Arr))
			for (const TSharedPtr<FJsonValue>& V : *Arr) Out.Add(V->AsNumber());
	}
}

// ParametricScenes.Parity.GroupsPartial: for the 3 reference cases, Floor/Walls/Gates counts match exactly and
// the partial checksum over those prims matches partialSum.FloorWallsGates (tol 1e-3); first prims match 1e-9.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPSParityGroupsPartialTest, "ParametricScenes.Parity.GroupsPartial",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FPSParityGroupsPartialTest::RunTest(const FString& Parameters)
{
	const TSharedPtr<FJsonObject> Root = PSTest::LoadExpectedJson();
	if (!TestTrue(TEXT("expected.json loaded"), Root.IsValid())) return false;
	const TArray<TSharedPtr<FJsonValue>>* Cases = nullptr;
	if (!TestTrue(TEXT("expected.json has cases"), Root->TryGetArrayField(TEXT("cases"), Cases))) return false;
	TestEqual(TEXT("case count"), Cases->Num(), 3);

	const TCHAR* Groups[3] = { TEXT("Floor"), TEXT("Walls"), TEXT("Gates") };
	for (int32 Ci = 0; Ci < Cases->Num(); Ci++)
	{
		const TSharedPtr<FJsonObject> Case = (*Cases)[Ci]->AsObject();
		const TSharedPtr<FJsonObject> ParamObj = Case->GetObjectField(TEXT("params"));
		FPSParams Params;
		for (const auto& Kv : ParamObj->Values) Params.Add(FString(Kv.Key), Kv.Value->AsNumber());

		const FPSSceneOutput Out = PSWell::Build(Params);
		const FString Tag = FString::Printf(TEXT("case %d (D=%g H=%g W=%g)"), Ci, Params.FindChecked(TEXT("D")), Params.FindChecked(TEXT("H")), Params.FindChecked(TEXT("W")));

		// counts per group
		const TSharedPtr<FJsonObject> GroupObj = Case->GetObjectField(TEXT("groups"));
		TMap<FString, int32> Counts;
		double Partial = 0.0;
		for (int32 I = 0; I < Out.Prims.Num(); I++)
		{
			const FPSPrimitive& P = Out.Prims[I];
			Counts.FindOrAdd(P.Group)++;
			if (P.Group == TEXT("Floor") || P.Group == TEXT("Walls") || P.Group == TEXT("Gates")) Partial += PrimChecksum(P, I + 1);
		}
		for (const TCHAR* G : Groups)
		{
			const int32 Want = static_cast<int32>(GroupObj->GetNumberField(G));
			const int32* Got = Counts.Find(G);
			TestEqual(*FString::Printf(TEXT("%s %s count"), *Tag, G), Got ? *Got : 0, Want);
			AddInfo(FString::Printf(TEXT("%s %s: %d (expected %d)"), *Tag, G, Got ? *Got : 0, Want));
		}

		const double WantSum = Case->GetObjectField(TEXT("partialSum"))->GetNumberField(TEXT("FloorWallsGates"));
		AddInfo(FString::Printf(TEXT("%s partial sum %.6f (expected %.6f, diff %.3g)"), *Tag, Partial, WantSum, Partial - WantSum));
		TestTrue(*FString::Printf(TEXT("%s partial sum %.6f vs %.6f"), *Tag, Partial, WantSum), FMath::Abs(Partial - WantSum) <= kSumTol);

		// first primitives of each group: cf, size, colour, shape, material, decor
		const TSharedPtr<FJsonObject> FirstObj = Case->GetObjectField(TEXT("firstPrims"));
		for (const TCHAR* G : Groups)
		{
			const TArray<TSharedPtr<FJsonValue>>* List = nullptr;
			if (!FirstObj->TryGetArrayField(G, List)) { AddError(FString::Printf(TEXT("%s: no firstPrims for %s"), *Tag, G)); continue; }
			int32 Seen = 0;
			for (const FPSPrimitive& P : Out.Prims)
			{
				if (P.Group != G) continue;
				if (Seen >= List->Num()) break;
				const TSharedPtr<FJsonObject> Want = (*List)[Seen]->AsObject();
				TArray<double> Cf, Size, Color;
				ReadNumbers(Want, TEXT("cf"), Cf);
				ReadNumbers(Want, TEXT("size"), Size);
				ReadNumbers(Want, TEXT("color"), Color);
				bool bOk = Cf.Num() == 12 && Size.Num() == 3 && Color.Num() == 3;
				for (int32 K = 0; bOk && K < 12; K++) bOk = FMath::Abs(P.Cf[K] - Cf[K]) <= kPrimTol;
				for (int32 K = 0; bOk && K < 3; K++) bOk = FMath::Abs(P.Size[K] - Size[K]) <= kPrimTol && FMath::Abs(P.Color[K] - Color[K]) <= kPrimTol;
				bOk = bOk && FString(PSShapeToString(P.Shape)) == Want->GetStringField(TEXT("shape"));
				bOk = bOk && FString(PSMaterialToString(P.Material)) == Want->GetStringField(TEXT("material"));
				bOk = bOk && P.bDecor == Want->GetBoolField(TEXT("decor"));
				if (!bOk) AddError(FString::Printf(TEXT("%s: %s prim #%d differs from expected"), *Tag, G, Seen));
				Seen++;
			}
			TestEqual(*FString::Printf(TEXT("%s %s first prims compared"), *Tag, G), Seen, List->Num());
		}
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
