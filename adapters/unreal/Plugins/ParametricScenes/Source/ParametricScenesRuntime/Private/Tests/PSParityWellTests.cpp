// Parity tests of the Well Sanctuary port (C++ PSWellSanctuary.cpp) against adapters/unreal/test/expected.json.
// TS source of truth: packages/scene-well/src/index.ts (build, views, preview, constrain) and packages/core/test/checksum.ts
// (checksum formula). References in expected.json come from the TS logic run as plain JS (V8, browser) by
// adapters/unreal/test/dump_expected.ts. Tests: Parity.Checksum, Parity.Groups, Parity.Views.
// Like dump_expected.ts, every case calls Constrain() before Build().
// A missing field in expected.json is reported with AddError (test fails); it never crashes the editor.
#include "Misc/AutomationTest.h"
#include "Core/PSEmitter.h"
#include "Scenes/PSWellSanctuary.h"
#include "Tests/PSTestUtil.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace
{
	// Allowed absolute error of the checksum. Tunable (task: 1e-3; sin/cos of C++ and V8 can differ in the last bit).
	constexpr double kSumTol = 1e-3;
	// Allowed absolute error of single numbers (primitives, info, lights, beams, ground, views). Tunable.
	constexpr double kPrimTol = 1e-9;
	// How many first primitives per group expected.json stores (dump_expected.ts: 5). Used only in messages.
	constexpr int32 kFirstPrimsPerGroup = 5;

	// One reference case with the C++ output built from its params.
	struct FCaseData
	{
		TSharedPtr<FJsonObject> Obj;
		FPSParams Params;
		FString Tag;
		FPSSceneOutput Out;
	};

	// Same formula as packages/core/test/checksum.ts for one primitive; Index is 1-based and runs over ALL prims.
	double PrimChecksum(const FPSPrimitive& P, int32 Index)
	{
		double Sum = 0.0;
		for (int32 J = 0; J < 12; J++) Sum += P.Cf[J] * (((Index + J + 1) % 7) + 1);
		Sum += P.Size.X * 2.0 + P.Size.Y * 3.0 + P.Size.Z * 4.0;
		Sum += P.Color.X + P.Color.Y + P.Color.Z;
		return Sum;
	}

	// Reads field F of O as a number into Out; false if missing or not a number.
	bool GetNum(const TSharedPtr<FJsonObject>& O, const TCHAR* F, double& Out)
	{
		return O.IsValid() && O->TryGetNumberField(FString(F), Out);
	}

	// Reads field F of O as an array of exactly N numbers; false if missing, wrong length or not numbers.
	bool GetNums(const TSharedPtr<FJsonObject>& O, const TCHAR* F, int32 N, TArray<double>& Out)
	{
		Out.Reset();
		const TArray<TSharedPtr<FJsonValue>>* Arr = nullptr;
		if (!O.IsValid() || !O->TryGetArrayField(FString(F), Arr) || Arr->Num() != N) return false;
		for (const TSharedPtr<FJsonValue>& V : *Arr)
		{
			double D = 0.0;
			if (!V.IsValid() || !V->TryGetNumber(D)) return false;
			Out.Add(D);
		}
		return true;
	}

	// Reads field F of O as a string; false if missing.
	bool GetStr(const TSharedPtr<FJsonObject>& O, const TCHAR* F, FString& Out)
	{
		return O.IsValid() && O->TryGetStringField(FString(F), Out);
	}

	// Reads field F of O as a sub-object; null if missing or not an object (JSON null included).
	TSharedPtr<FJsonObject> GetObj(const TSharedPtr<FJsonObject>& O, const TCHAR* F)
	{
		const TSharedPtr<FJsonObject>* Sub = nullptr;
		if (O.IsValid() && O->TryGetObjectField(FString(F), Sub) && Sub && Sub->IsValid()) return *Sub;
		return nullptr;
	}

	// Reads field F of O as an array of objects; false if missing. Null items are kept as null pointers (callers check).
	bool GetObjArray(const TSharedPtr<FJsonObject>& O, const TCHAR* F, TArray<TSharedPtr<FJsonObject>>& Out)
	{
		Out.Reset();
		const TArray<TSharedPtr<FJsonValue>>* Arr = nullptr;
		if (!O.IsValid() || !O->TryGetArrayField(FString(F), Arr)) return false;
		for (const TSharedPtr<FJsonValue>& V : *Arr) Out.Add(V.IsValid() ? V->AsObject() : nullptr);
		return true;
	}

	// |A - B| <= Tol, else AddError with What. Returns the result.
	bool Near(FAutomationTestBase& T, const FString& What, double A, double B, double Tol = kPrimTol)
	{
		if (FMath::Abs(A - B) <= Tol) return true;
		T.AddError(FString::Printf(TEXT("%s: got %.12g, expected %.12g (diff %.3g)"), *What, A, B, A - B));
		return false;
	}

	// Compares a vector with the JSON array F of O (3 numbers). A missing field is an error.
	bool NearVec(FAutomationTestBase& T, const FString& What, const FVector& V, const TSharedPtr<FJsonObject>& O, const TCHAR* F)
	{
		TArray<double> W;
		if (!GetNums(O, F, 3, W)) { T.AddError(FString::Printf(TEXT("%s: expected.json has no 3-number field '%s'"), *What, F)); return false; }
		bool bOk = true;
		bOk &= Near(T, What + TEXT(".x"), V.X, W[0]);
		bOk &= Near(T, What + TEXT(".y"), V.Y, W[1]);
		bOk &= Near(T, What + TEXT(".z"), V.Z, W[2]);
		return bOk;
	}

	// Describes the difference between a primitive and its expected JSON (cf, size, color, shape, material, decor).
	// Returns an empty string if they match; otherwise the first differing field.
	FString DescribePrimDiff(const FPSPrimitive& P, const TSharedPtr<FJsonObject>& Want)
	{
		if (!Want.IsValid()) return TEXT("expected primitive is not an object");
		TArray<double> Cf, Size, Color;
		if (!GetNums(Want, TEXT("cf"), 12, Cf) || !GetNums(Want, TEXT("size"), 3, Size) || !GetNums(Want, TEXT("color"), 3, Color)) return TEXT("expected primitive lacks cf/size/color");
		for (int32 K = 0; K < 12; K++)
			if (P.Cf.Num() != 12 || FMath::Abs(P.Cf[K] - Cf[K]) > kPrimTol) return FString::Printf(TEXT("cf[%d]: got %.12g, expected %.12g"), K, P.Cf.IsValidIndex(K) ? P.Cf[K] : 0.0, Cf[K]);
		for (int32 K = 0; K < 3; K++)
			if (FMath::Abs(P.Size[K] - Size[K]) > kPrimTol) return FString::Printf(TEXT("size[%d]: got %.12g, expected %.12g"), K, P.Size[K], Size[K]);
		for (int32 K = 0; K < 3; K++)
			if (FMath::Abs(P.Color[K] - Color[K]) > kPrimTol) return FString::Printf(TEXT("color[%d]: got %.12g, expected %.12g"), K, P.Color[K], Color[K]);
		FString Shape, Mat;
		bool bDecor = false;
		if (!GetStr(Want, TEXT("shape"), Shape) || !GetStr(Want, TEXT("material"), Mat) || !Want->TryGetBoolField(TEXT("decor"), bDecor)) return TEXT("expected primitive lacks shape/material/decor");
		if (Shape != PSShapeToString(P.Shape)) return FString::Printf(TEXT("shape: got %s, expected %s"), PSShapeToString(P.Shape), *Shape);
		if (Mat != PSMaterialToString(P.Material)) return FString::Printf(TEXT("material: got %s, expected %s"), PSMaterialToString(P.Material), *Mat);
		if (bDecor != P.bDecor) return FString::Printf(TEXT("decor: got %d, expected %d"), P.bDecor ? 1 : 0, bDecor ? 1 : 0);
		return FString();
	}

	// Walks the prims in order and compares each with firstPrims[group][index within group] (only the first
	// kFirstPrimsPerGroup per group are stored). Reports the first difference (global index, group, field).
	// Returns true if a difference was found.
	bool FindFirstDifferentPrim(const FPSSceneOutput& Out, const TSharedPtr<FJsonObject>& FirstPrims, FString& Report)
	{
		if (!FirstPrims.IsValid()) { Report = TEXT("expected.json has no firstPrims object"); return true; }
		TMap<FString, int32> Seen;
		for (int32 I = 0; I < Out.Prims.Num(); I++)
		{
			const FPSPrimitive& P = Out.Prims[I];
			int32& N = Seen.FindOrAdd(P.Group);
			const int32 InGroup = N++;
			const TArray<TSharedPtr<FJsonValue>>* List = nullptr;
			if (!FirstPrims->TryGetArrayField(P.Group, List)) { Report = FString::Printf(TEXT("prim #%d (group %s #%d): expected.json has no firstPrims for this group (group appears only in C++?)"), I, *P.Group, InGroup); return true; }
			if (InGroup >= List->Num()) continue;
			const FString Diff = DescribePrimDiff(P, (*List)[InGroup].IsValid() ? (*List)[InGroup]->AsObject() : nullptr);
			if (!Diff.IsEmpty()) { Report = FString::Printf(TEXT("first differing prim: #%d (0-based, global), group %s, #%d in group: %s"), I, *P.Group, InGroup, *Diff); return true; }
		}
		Report = FString::Printf(TEXT("the first %d prims of every group match; the difference is further in (expected.json stores only those)"), kFirstPrimsPerGroup);
		return false;
	}

	// Loads expected.json, reads the 3 cases (params, build with Constrain before Build) into Cases.
	// Any missing field -> AddError and false.
	bool LoadCases(FAutomationTestBase& T, TArray<FCaseData>& Cases)
	{
		const TSharedPtr<FJsonObject> Root = PSTest::LoadExpectedJson();
		if (!T.TestTrue(TEXT("expected.json loaded"), Root.IsValid())) return false;
		TArray<TSharedPtr<FJsonObject>> Objs;
		if (!GetObjArray(Root, TEXT("cases"), Objs)) { T.AddError(TEXT("expected.json has no 'cases' array")); return false; }
		if (!T.TestEqual(TEXT("case count"), Objs.Num(), 3)) return false;
		for (int32 Ci = 0; Ci < Objs.Num(); Ci++)
		{
			FCaseData& C = Cases.AddDefaulted_GetRef();
			C.Obj = Objs[Ci];
			if (!C.Obj.IsValid()) { T.AddError(FString::Printf(TEXT("case %d is not an object"), Ci)); return false; }
			const TSharedPtr<FJsonObject> ParamObj = GetObj(C.Obj, TEXT("params"));
			if (!ParamObj.IsValid()) { T.AddError(FString::Printf(TEXT("case %d: no 'params' object"), Ci)); return false; }
			for (const auto& Kv : ParamObj->Values)
			{
				double V = 0.0;
				if (!Kv.Value.IsValid() || !Kv.Value->TryGetNumber(V)) { T.AddError(FString::Printf(TEXT("case %d: param %s is not a number"), Ci, *Kv.Key)); return false; }
				C.Params.Add(FString(Kv.Key), V);
			}
			for (const TCHAR* Key : { TEXT("H"), TEXT("D"), TEXT("W") })
			{
				if (!C.Params.Contains(Key)) { T.AddError(FString::Printf(TEXT("case %d: param %s missing"), Ci, Key)); return false; }
			}
			C.Tag = FString::Printf(TEXT("case %d (D=%g H=%g W=%g)"), Ci, C.Params.FindChecked(TEXT("D")), C.Params.FindChecked(TEXT("H")), C.Params.FindChecked(TEXT("W")));
			PSWell::Constrain(C.Params); // like dump_expected.ts: scene.constrain?.(p) before build
			C.Out = PSWell::Build(C.Params);
		}
		return true;
	}

	// Counts of C++ prims per group.
	TMap<FString, int32> CountGroups(const FPSSceneOutput& Out)
	{
		TMap<FString, int32> Counts;
		for (const FPSPrimitive& P : Out.Prims) Counts.FindOrAdd(P.Group)++;
		return Counts;
	}

	// Compares one light (or beam) JSON entry fields; used by the Groups test.
	void CompareLight(FAutomationTestBase& T, const FString& Tag, const FPSLight& L, const TSharedPtr<FJsonObject>& W)
	{
		if (!W.IsValid()) { T.AddError(Tag + TEXT(": expected light is not an object")); return; }
		FString Kind, Group, Name;
		if (!GetStr(W, TEXT("kind"), Kind) || !GetStr(W, TEXT("group"), Group) || !GetStr(W, TEXT("name"), Name)) { T.AddError(Tag + TEXT(": expected light lacks kind/group/name")); return; }
		T.TestEqual(*(Tag + TEXT(" kind")), FString(L.Kind == EPSLightKind::Spot ? TEXT("spot") : TEXT("point")), Kind);
		T.TestEqual(*(Tag + TEXT(" group")), L.Group, Group);
		T.TestEqual(*(Tag + TEXT(" name")), L.Name, Name);
		NearVec(T, Tag + TEXT(" pos"), L.Pos, W, TEXT("pos"));
		NearVec(T, Tag + TEXT(" color"), L.Color, W, TEXT("color"));
		double D = 0.0;
		if (GetNum(W, TEXT("brightness"), D)) Near(T, Tag + TEXT(" brightness"), L.Brightness, D); else T.AddError(Tag + TEXT(": no brightness in expected.json"));
		if (GetNum(W, TEXT("range"), D)) Near(T, Tag + TEXT(" range"), L.Range, D); else T.AddError(Tag + TEXT(": no range in expected.json"));
		// optional fields: present in expected <=> set in C++
		if (W->HasField(TEXT("dir")))
		{
			if (!T.TestTrue(*(Tag + TEXT(" dir is set")), L.Dir.IsSet())) {} else NearVec(T, Tag + TEXT(" dir"), L.Dir.GetValue(), W, TEXT("dir"));
		}
		else T.TestFalse(*(Tag + TEXT(" dir is unset")), L.Dir.IsSet());
		if (GetNum(W, TEXT("angle"), D))
		{
			if (T.TestTrue(*(Tag + TEXT(" angle is set")), L.Angle.IsSet())) Near(T, Tag + TEXT(" angle"), L.Angle.GetValue(), D);
		}
		else T.TestFalse(*(Tag + TEXT(" angle is unset")), L.Angle.IsSet());
		bool bSh = false;
		if (W->TryGetBoolField(TEXT("shadows"), bSh))
		{
			if (T.TestTrue(*(Tag + TEXT(" shadows is set")), L.Shadows.IsSet())) T.TestEqual(*(Tag + TEXT(" shadows")), L.Shadows.GetValue(), bSh);
		}
		else T.TestFalse(*(Tag + TEXT(" shadows is unset")), L.Shadows.IsSet());
	}
}

// ParametricScenes.Parity.Checksum: the 3 reference cases (default, min, max). Part count exact; checksum
// over ALL prims (formula of checksum.ts) within 1e-3 of cases[i].sum. On mismatch prints the first differing
// primitive against firstPrims (global index, group) and the per-group counts.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPSParityChecksumTest, "ParametricScenes.Parity.Checksum",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FPSParityChecksumTest::RunTest(const FString& Parameters)
{
	TArray<FCaseData> Cases;
	if (!LoadCases(*this, Cases)) return false;
	for (const FCaseData& C : Cases)
	{
		double WantSum = 0.0;
		double WantPartsD = 0.0;
		if (!GetNum(C.Obj, TEXT("sum"), WantSum) || !GetNum(C.Obj, TEXT("parts"), WantPartsD)) { AddError(C.Tag + TEXT(": expected.json has no sum/parts")); continue; }
		const int32 WantParts = static_cast<int32>(WantPartsD);

		double Sum = 0.0;
		for (int32 I = 0; I < C.Out.Prims.Num(); I++) Sum += PrimChecksum(C.Out.Prims[I], I + 1);

		const bool bPartsOk = C.Out.Prims.Num() == WantParts;
		const bool bSumOk = FMath::Abs(Sum - WantSum) <= kSumTol;
		AddInfo(FString::Printf(TEXT("%s: parts %d (expected %d), sum %.6f (expected %.6f, diff %.3g)"), *C.Tag, C.Out.Prims.Num(), WantParts, Sum, WantSum, Sum - WantSum));
		TestEqual(*FString::Printf(TEXT("%s parts"), *C.Tag), C.Out.Prims.Num(), WantParts);
		TestTrue(*FString::Printf(TEXT("%s sum %.6f vs %.6f (|diff| <= %g)"), *C.Tag, Sum, WantSum, kSumTol), bSumOk);

		if (!bPartsOk || !bSumOk)
		{
			FString Report;
			FindFirstDifferentPrim(C.Out, GetObj(C.Obj, TEXT("firstPrims")), Report);
			AddError(C.Tag + TEXT(": ") + Report);
			const TSharedPtr<FJsonObject> Groups = GetObj(C.Obj, TEXT("groups"));
			const TMap<FString, int32> Counts = CountGroups(C.Out);
			if (Groups.IsValid())
			{
				for (const auto& Kv : Groups->Values)
				{
					double W = 0.0;
					const int32* Got = Counts.Find(FString(Kv.Key));
					if (Kv.Value.IsValid() && Kv.Value->TryGetNumber(W) && (Got ? *Got : 0) != static_cast<int32>(W))
						AddError(FString::Printf(TEXT("%s: group %s has %d prims, expected %d"), *C.Tag, *Kv.Key, Got ? *Got : 0, static_cast<int32>(W)));
				}
			}
		}
	}
	return true;
}

// ParametricScenes.Parity.Groups (includes the former GroupsPartial): for the 3 cases
//  - prim count of EVERY group exactly as expected (and no extra groups in C++);
//  - partialSum.FloorWallsGates (checksum of the Floor/Walls/Gates prims over global indices) within 1e-3;
//  - first 5 prims of every group (cf, size, color, shape, material, decor) within 1e-9;
//  - info (all keys), lights (kind, pos, dir, color, brightness, range, angle, shadows, group, name), beams, ground within 1e-9.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPSParityGroupsTest, "ParametricScenes.Parity.Groups",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FPSParityGroupsTest::RunTest(const FString& Parameters)
{
	TArray<FCaseData> Cases;
	if (!LoadCases(*this, Cases)) return false;
	for (const FCaseData& C : Cases)
	{
		// ---- counts per group
		const TSharedPtr<FJsonObject> GroupObj = GetObj(C.Obj, TEXT("groups"));
		if (!GroupObj.IsValid()) { AddError(C.Tag + TEXT(": expected.json has no 'groups'")); continue; }
		const TMap<FString, int32> Counts = CountGroups(C.Out);
		for (const auto& Kv : GroupObj->Values)
		{
			double Want = 0.0;
			if (!Kv.Value.IsValid() || !Kv.Value->TryGetNumber(Want)) { AddError(FString::Printf(TEXT("%s: group %s count is not a number"), *C.Tag, *Kv.Key)); continue; }
			const int32* Got = Counts.Find(FString(Kv.Key));
			TestEqual(*FString::Printf(TEXT("%s %s count"), *C.Tag, *Kv.Key), Got ? *Got : 0, static_cast<int32>(Want));
		}
		for (const auto& Kv : Counts)
		{
			if (!GroupObj->HasField(FString(Kv.Key))) AddError(FString::Printf(TEXT("%s: C++ has group %s (%d prims) that expected.json lacks"), *C.Tag, *Kv.Key, Kv.Value));
		}

		// ---- partial checksum Floor + Walls + Gates
		double Partial = 0.0;
		for (int32 I = 0; I < C.Out.Prims.Num(); I++)
		{
			const FString& G = C.Out.Prims[I].Group;
			if (G == TEXT("Floor") || G == TEXT("Walls") || G == TEXT("Gates")) Partial += PrimChecksum(C.Out.Prims[I], I + 1);
		}
		const TSharedPtr<FJsonObject> PartialObj = GetObj(C.Obj, TEXT("partialSum"));
		double WantPartial = 0.0;
		if (!GetNum(PartialObj, TEXT("FloorWallsGates"), WantPartial)) AddError(C.Tag + TEXT(": expected.json has no partialSum.FloorWallsGates"));
		else
		{
			AddInfo(FString::Printf(TEXT("%s partial sum %.6f (expected %.6f, diff %.3g)"), *C.Tag, Partial, WantPartial, Partial - WantPartial));
			TestTrue(*FString::Printf(TEXT("%s partial sum %.6f vs %.6f"), *C.Tag, Partial, WantPartial), FMath::Abs(Partial - WantPartial) <= kSumTol);
		}

		// ---- first prims of every group
		FString Report;
		if (FindFirstDifferentPrim(C.Out, GetObj(C.Obj, TEXT("firstPrims")), Report)) AddError(C.Tag + TEXT(": ") + Report);
		// every expected group must also have all its stored first prims present in C++
		const TSharedPtr<FJsonObject> FirstObj = GetObj(C.Obj, TEXT("firstPrims"));
		if (FirstObj.IsValid())
		{
			for (const auto& Kv : FirstObj->Values)
			{
				const TArray<TSharedPtr<FJsonValue>>* List = nullptr;
				if (!Kv.Value.IsValid() || !Kv.Value->TryGetArray(List)) { AddError(FString::Printf(TEXT("%s: firstPrims.%s is not an array"), *C.Tag, *Kv.Key)); continue; }
				const int32* Got = Counts.Find(FString(Kv.Key));
				if ((Got ? *Got : 0) < List->Num()) AddError(FString::Printf(TEXT("%s: group %s has fewer prims (%d) than expected first prims (%d)"), *C.Tag, *Kv.Key, Got ? *Got : 0, List->Num()));
			}
		}

		// ---- info: all keys
		const TSharedPtr<FJsonObject> InfoObj = GetObj(C.Obj, TEXT("info"));
		if (!InfoObj.IsValid()) AddError(C.Tag + TEXT(": expected.json has no 'info'"));
		else
		{
			for (const auto& Kv : InfoObj->Values)
			{
				double Want = 0.0;
				const double* Got = C.Out.Info.Find(FString(Kv.Key));
				if (!Kv.Value.IsValid() || !Kv.Value->TryGetNumber(Want)) { AddError(FString::Printf(TEXT("%s: info.%s is not a number"), *C.Tag, *Kv.Key)); continue; }
				if (!Got) { AddError(FString::Printf(TEXT("%s: info.%s missing in C++"), *C.Tag, *Kv.Key)); continue; }
				Near(*this, FString::Printf(TEXT("%s info.%s"), *C.Tag, *Kv.Key), *Got, Want);
			}
			TestEqual(*FString::Printf(TEXT("%s info key count"), *C.Tag), C.Out.Info.Num(), InfoObj->Values.Num());
		}

		// ---- lights
		TArray<TSharedPtr<FJsonObject>> WantLights;
		if (!GetObjArray(C.Obj, TEXT("lights"), WantLights)) AddError(C.Tag + TEXT(": expected.json has no 'lights'"));
		else if (TestEqual(*FString::Printf(TEXT("%s light count"), *C.Tag), C.Out.Lights.Num(), WantLights.Num()))
		{
			for (int32 I = 0; I < WantLights.Num(); I++) CompareLight(*this, FString::Printf(TEXT("%s light[%d]"), *C.Tag, I), C.Out.Lights[I], WantLights[I]);
		}

		// ---- beams
		TArray<TSharedPtr<FJsonObject>> WantBeams;
		if (!GetObjArray(C.Obj, TEXT("beams"), WantBeams)) AddError(C.Tag + TEXT(": expected.json has no 'beams'"));
		else if (TestEqual(*FString::Printf(TEXT("%s beam count"), *C.Tag), C.Out.Beams.Num(), WantBeams.Num()))
		{
			for (int32 I = 0; I < WantBeams.Num(); I++)
			{
				const FString BTag = FString::Printf(TEXT("%s beam[%d]"), *C.Tag, I);
				const FPSBeam& B = C.Out.Beams[I];
				const TSharedPtr<FJsonObject>& W = WantBeams[I];
				if (!W.IsValid()) { AddError(BTag + TEXT(": expected beam is not an object")); continue; }
				NearVec(*this, BTag + TEXT(" from"), B.From, W, TEXT("from"));
				NearVec(*this, BTag + TEXT(" to"), B.To, W, TEXT("to"));
				NearVec(*this, BTag + TEXT(" color"), B.Color, W, TEXT("color"));
				double D = 0.0;
				if (GetNum(W, TEXT("w0"), D)) Near(*this, BTag + TEXT(" w0"), B.W0, D); else AddError(BTag + TEXT(": no w0"));
				if (GetNum(W, TEXT("w1"), D)) Near(*this, BTag + TEXT(" w1"), B.W1, D); else AddError(BTag + TEXT(": no w1"));
				FString Name;
				if (GetStr(W, TEXT("name"), Name)) TestEqual(*(BTag + TEXT(" name")), B.Name, Name); else AddError(BTag + TEXT(": no name"));
			}
		}

		// ---- ground ring (JSON null = no ground)
		if (!C.Obj->HasField(TEXT("ground"))) AddError(C.Tag + TEXT(": expected.json has no 'ground' field"));
		else
		{
			const TSharedPtr<FJsonObject> G = GetObj(C.Obj, TEXT("ground"));
			if (!G.IsValid()) TestFalse(*(C.Tag + TEXT(" ground is unset")), C.Out.Ground.IsSet());
			else if (TestTrue(*(C.Tag + TEXT(" ground is set")), C.Out.Ground.IsSet()))
			{
				double D = 0.0;
				if (GetNum(G, TEXT("y"), D)) Near(*this, C.Tag + TEXT(" ground.y"), C.Out.Ground->Y, D); else AddError(C.Tag + TEXT(": ground has no y"));
				if (GetNum(G, TEXT("inner"), D)) Near(*this, C.Tag + TEXT(" ground.inner"), C.Out.Ground->Inner, D); else AddError(C.Tag + TEXT(": ground has no inner"));
				if (GetNum(G, TEXT("outer"), D)) Near(*this, C.Tag + TEXT(" ground.outer"), C.Out.Ground->Outer, D); else AddError(C.Tag + TEXT(": ground has no outer"));
			}
		}
	}
	return true;
}

// ParametricScenes.Parity.Views: the 9 camera views at default parameters give id/eye/target/fov (1e-9) as in
// expected.json; the preview script has the same number of steps and every step (do, view, dur, spin, key, to, on) matches.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPSParityViewsTest, "ParametricScenes.Parity.Views",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FPSParityViewsTest::RunTest(const FString& Parameters)
{
	const TSharedPtr<FJsonObject> Root = PSTest::LoadExpectedJson();
	if (!TestTrue(TEXT("expected.json loaded"), Root.IsValid())) return false;
	const FPSSceneDef& Def = PSWell::GetSceneDef();

	TestEqual(TEXT("scene id"), Def.Id, FString(TEXT("well-sanctuary")));
	TestEqual(TEXT("scene title"), Def.Title, FString(TEXT("Well Sanctuary")));
	TestEqual(TEXT("param count"), Def.Params.Num(), 3);
	const FPSParams Defaults = PSDefaults(Def);
	TestEqual(TEXT("default H"), Defaults.FindRef(TEXT("H")), 44.0);
	TestEqual(TEXT("default D"), Defaults.FindRef(TEXT("D")), 120.0);
	TestEqual(TEXT("default W"), Defaults.FindRef(TEXT("W")), 22.0);

	// ---- views
	TArray<TSharedPtr<FJsonObject>> Views;
	if (!GetObjArray(Root, TEXT("views"), Views)) AddError(TEXT("expected.json has no 'views' array"));
	else if (TestEqual(TEXT("view count"), Def.Views.Num(), Views.Num()))
	{
		TestEqual(TEXT("view count is 9"), Views.Num(), 9);
		for (int32 I = 0; I < Views.Num(); I++)
		{
			FString Id;
			if (!GetStr(Views[I], TEXT("id"), Id)) { AddError(FString::Printf(TEXT("views[%d]: no id"), I)); continue; }
			TestEqual(*FString::Printf(TEXT("views[%d] id"), I), Def.Views[I].Id, Id);
			if (!Def.Views[I].Get) { AddError(FString::Printf(TEXT("view %s has no Get"), *Id)); continue; }
			const FPSViewPose Pose = Def.Views[I].Get(Defaults);
			NearVec(*this, FString::Printf(TEXT("view %s eye"), *Id), Pose.Eye, Views[I], TEXT("eye"));
			NearVec(*this, FString::Printf(TEXT("view %s target"), *Id), Pose.Target, Views[I], TEXT("target"));
			double Fov = 0.0;
			if (GetNum(Views[I], TEXT("fov"), Fov)) Near(*this, FString::Printf(TEXT("view %s fov"), *Id), Pose.Fov, Fov); else AddError(FString::Printf(TEXT("view %s: no fov"), *Id));
		}
	}

	// ---- preview steps
	TArray<TSharedPtr<FJsonObject>> Steps;
	if (!GetObjArray(Root, TEXT("preview"), Steps)) AddError(TEXT("expected.json has no 'preview' array"));
	else if (TestEqual(TEXT("preview step count"), Def.Preview.Num(), Steps.Num()))
	{
		for (int32 I = 0; I < Steps.Num(); I++)
		{
			const FString Tag = FString::Printf(TEXT("preview[%d]"), I);
			const FPSPreviewStep& S = Def.Preview[I];
			const TSharedPtr<FJsonObject>& W = Steps[I];
			FString Do;
			if (!GetStr(W, TEXT("do"), Do)) { AddError(Tag + TEXT(": no 'do'")); continue; }
			const TCHAR* Kinds[] = { TEXT("view"), TEXT("param"), TEXT("toggle"), TEXT("strike"), TEXT("wait") }; // order of EPSPreviewStepKind
			TestEqual(*(Tag + TEXT(" do")), FString(Kinds[static_cast<int32>(S.Kind)]), Do);
			// view: present in expected <=> the step is a view step; compare
			FString Str;
			if (GetStr(W, TEXT("view"), Str)) TestEqual(*(Tag + TEXT(" view")), S.View, Str); else TestTrue(*(Tag + TEXT(" has no view")), S.View.IsEmpty());
			if (GetStr(W, TEXT("key"), Str)) TestEqual(*(Tag + TEXT(" key")), S.Key, Str); else TestTrue(*(Tag + TEXT(" has no key")), S.Key.IsEmpty());
			double D = 0.0;
			if (GetNum(W, TEXT("dur"), D)) Near(*this, Tag + TEXT(" dur"), S.Dur, D); else TestEqual(*(Tag + TEXT(" has no dur")), S.Dur, 0.0);
			if (GetNum(W, TEXT("spin"), D))
			{
				if (TestTrue(*(Tag + TEXT(" spin is set")), S.Spin.IsSet())) Near(*this, Tag + TEXT(" spin"), S.Spin.GetValue(), D);
			}
			else TestFalse(*(Tag + TEXT(" spin is unset")), S.Spin.IsSet());
			if (GetNum(W, TEXT("to"), D)) Near(*this, Tag + TEXT(" to"), S.To, D); else TestEqual(*(Tag + TEXT(" has no to")), S.To, 0.0);
			bool bOn = false;
			if (W.IsValid() && W->TryGetBoolField(TEXT("on"), bOn)) TestEqual(*(Tag + TEXT(" on")), S.bOn, bOn); else TestFalse(*(Tag + TEXT(" has no on")), S.bOn);
		}
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
