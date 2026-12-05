// Test ParametricScenes.View: the camera logic of APSViewController (no PIE; a scratch world, the controller is stepped by hand).
// 1) the 9 views at the defaults: ShotOf -> ToUE: position = ToUE(eye), forward = ToUE(target - eye) (1e-9), vertical fov from FocalLength and the 20.25 mm
//    sensor height = the fov of the view (1e-9); 2) Ease: 0, 0.5, 1 and monotone; 3) fly: t = 0 is the start shot, the middle (ease(0.5) = 0.5) is the
//    position midpoint and a half-angle slerp, t = dur is the target shot, PS_Camera gets the UE transform and the focal length;
//    4) spin: after N steps the camera equals CFrame.Angles(0, spin * sum(dt), 0) * base and positive spin is counter-clockwise seen from above (in
//    Roblox and, after ToUE, in Unreal); 5) PS_Camera is configured (sensor 36 x 20.25, bConstrainAspectRatio, no focus).
#include "Misc/AutomationTest.h"

#include "Adapter/PSConvert.h"
#include "Scenes/PSWellSanctuary.h"
#include "View/PSViewController.h"
#include "Adapter/PSSceneActor.h"

#include "CineCameraActor.h"
#include "CineCameraComponent.h"
#include "Engine/Engine.h"
#include "Engine/World.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace
{
	// Tolerance of the exact checks (task: 1e-9).
	constexpr double kTol = 1e-9;

	// Largest difference between the axes (columns) of two Roblox frames.
	double FrameAxisError(const FPSCFrame& A, const FPSCFrame& B)
	{
		return FMath::Max3((A.RightVector() - B.RightVector()).GetAbsMax(), (A.UpVector() - B.UpVector()).GetAbsMax(), (A.BackVector() - B.BackVector()).GetAbsMax());
	}

	// Angle in radians between the look directions of two frames.
	double LookAngle(const FPSCFrame& A, const FPSCFrame& B)
	{
		return FMath::Acos(FMath::Clamp(FVector::DotProduct(A.BackVector(), B.BackVector()), -1.0, 1.0));
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPSViewTest, "ParametricScenes.View", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Runs the checks listed in the file header. Manually changeable: kTol and the spin / dt series below.
bool FPSViewTest::RunTest(const FString& Parameters)
{
	const FPSSceneDef& Def = PSWell::GetSceneDef();
	const FPSParams Defaults = PSDefaults(Def);

	// ---- 1. the 9 views
	TestEqual(TEXT("view count"), Def.Views.Num(), 9);
	double MaxPos = 0.0, MaxDir = 0.0, MaxFov = 0.0;
	for (const FPSViewDef& V : Def.Views)
	{
		FPSShot Shot;
		if (!TestTrue(*FString::Printf(TEXT("ShotOf %s"), *V.Id), APSViewController::ShotOf(Defaults, V.Id, Shot))) continue;
		const FPSViewPose Pose = V.Get(Defaults);
		FTransform T; double Focal = 0.0;
		APSViewController::ToUE(Shot, T, Focal);
		const double EPos = FVector::Dist(T.GetLocation(), PSConvert::ToUE(Pose.Eye));
		const FVector Want = (PSConvert::ToUE(Pose.Target) - PSConvert::ToUE(Pose.Eye)).GetSafeNormal();
		const double EDir = (T.GetRotation().GetAxisX() - Want).GetAbsMax();
		const double VFov = FMath::RadiansToDegrees(2.0 * FMath::Atan(PSConvert::SensorHeightMm / (2.0 * Focal)));
		const double EFov = FMath::Abs(VFov - Pose.Fov);
		MaxPos = FMath::Max(MaxPos, EPos); MaxDir = FMath::Max(MaxDir, EDir); MaxFov = FMath::Max(MaxFov, EFov);
		TestTrue(*FString::Printf(TEXT("view %s: position = ToUE(eye) (err %.3g cm)"), *V.Id, EPos), EPos < 1e-6);
		TestTrue(*FString::Printf(TEXT("view %s: forward to ToUE(target) (err %.3g)"), *V.Id, EDir), EDir < kTol);
		TestTrue(*FString::Printf(TEXT("view %s: vertical fov from focal length = %.9f (err %.3g)"), *V.Id, VFov, EFov), EFov < kTol);
		TestEqual(*FString::Printf(TEXT("view %s: Shot.Fov"), *V.Id), Shot.Fov, Pose.Fov);
	}
	AddInfo(FString::Printf(TEXT("View: 9 views, max position error %.3g cm, forward error %.3g, vertical fov error %.3g deg"), MaxPos, MaxDir, MaxFov));

	// ---- 2. ease
	TestTrue(TEXT("ease(0) = 0"), FMath::Abs(APSViewController::Ease(0.0)) < kTol);
	TestTrue(TEXT("ease(0.5) = 0.5"), FMath::Abs(APSViewController::Ease(0.5) - 0.5) < kTol);
	TestTrue(TEXT("ease(1) = 1"), FMath::Abs(APSViewController::Ease(1.0) - 1.0) < kTol);
	double Prev = -1.0; bool bMonotone = true;
	for (int32 I = 0; I <= 100; I++) { const double E = APSViewController::Ease(I / 100.0); if (E < Prev) bMonotone = false; Prev = E; }
	TestTrue(TEXT("ease is monotone"), bMonotone);

	// ---- world, camera, controller (the camera is named PS_Camera so that Start() finds it)
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false, TEXT("PSViewTestWorld"));
	if (!TestNotNull(TEXT("scratch world"), World)) return false;
	FWorldContext& Ctx = GEngine->CreateNewWorldContext(EWorldType::EditorPreview);
	Ctx.SetCurrentWorld(World);
	FActorSpawnParameters CamSP; CamSP.Name = TEXT("PS_Camera");
	ACineCameraActor* Cam = World->SpawnActor<ACineCameraActor>(FVector(123.0, 456.0, 789.0), FRotator(10.0, 20.0, 5.0), CamSP);
	APSViewController* Ctrl = World->SpawnActor<APSViewController>();
	bool bOk = TestNotNull(TEXT("camera"), Cam) && TestNotNull(TEXT("controller"), Ctrl);
	if (bOk)
	{
		Ctrl->Start(); // links the camera, configures it, flies to overview and finishes the 0.01 s fly
		TestTrue(TEXT("Start: scripted"), Ctrl->IsScripted());
		TestFalse(TEXT("Start: the start fly is finished"), Ctrl->IsFlying());
		FPSShot Overview; APSViewController::ShotOf(Defaults, TEXT("overview"), Overview);
		TestTrue(TEXT("Start: camera at overview"), (Ctrl->GetShot().Cf.P - Overview.Cf.P).GetAbsMax() < kTol && FrameAxisError(Ctrl->GetShot().Cf, Overview.Cf) < kTol);

		// ---- 5. camera setup
		UCineCameraComponent* C = Cam->GetCineCameraComponent();
		TestTrue(TEXT("camera: bConstrainAspectRatio"), C->bConstrainAspectRatio);
		TestEqual(TEXT("camera: sensor width"), static_cast<double>(C->Filmback.SensorWidth), 36.0);
		TestEqual(TEXT("camera: sensor height"), static_cast<double>(C->Filmback.SensorHeight), 20.25);
		TestTrue(TEXT("camera: aspect ratio 16:9"), FMath::Abs(C->AspectRatio - 16.0 / 9.0) < 1e-6);
		TestTrue(TEXT("camera: no focus (no DOF)"), C->FocusSettings.FocusMethod == ECameraFocusMethod::Disable);
		TestTrue(TEXT("camera: focal length = FocalLengthFromFov(overview fov)"), FMath::Abs(C->CurrentFocalLength - PSConvert::FocalLengthFromFov(Overview.Fov)) < 1e-3);
		TestTrue(TEXT("camera: transform = ToUE(overview)"), Cam->GetActorLocation().Equals(PSConvert::ToUE(Overview.Cf.P), 1e-6));

		// ---- 3. fly overview -> eye, 2 s
		const FPSShot From = Ctrl->GetShot();
		FPSShot To; APSViewController::ShotOf(Defaults, TEXT("eye"), To);
		Ctrl->FlyTo(TEXT("eye"), 2.0);
		TestTrue(TEXT("FlyTo: flying"), Ctrl->IsFlying());
		Ctrl->Step(0.0);
		TestTrue(TEXT("fly t=0: position = from"), (Ctrl->GetShot().Cf.P - From.Cf.P).GetAbsMax() < kTol);
		TestTrue(TEXT("fly t=0: rotation = from"), FrameAxisError(Ctrl->GetShot().Cf, From.Cf) < kTol);
		TestTrue(TEXT("fly t=0: fov = from"), FMath::Abs(Ctrl->GetShot().Fov - From.Fov) < kTol);
		Ctrl->Step(0.5); // t = 0.25, ease = 0.0625 (not the linear 0.25)
		{
			const double E = APSViewController::Ease(0.25);
			TestTrue(TEXT("ease(0.25) = 0.0625"), FMath::Abs(E - 0.0625) < kTol);
			const double EQ = (Ctrl->GetShot().Cf.P - PSV3::Lerp(From.Cf.P, To.Cf.P, E)).GetAbsMax();
			const double ELin = (Ctrl->GetShot().Cf.P - PSV3::Lerp(From.Cf.P, To.Cf.P, 0.25)).GetAbsMax();
			TestTrue(*FString::Printf(TEXT("fly t=0.25: position = lerp at ease(0.25)=0.0625 (err %.3g), not linear (distance %.3g)"), EQ, ELin), EQ < kTol && ELin > 1e-3);
			TestTrue(TEXT("fly t=0.25: fov = lerp at 0.0625"), FMath::Abs(Ctrl->GetShot().Fov - (From.Fov + (To.Fov - From.Fov) * E)) < kTol);
		}
		Ctrl->Step(0.5); // t = 0.5, ease = 0.5
		const FVector Mid = (From.Cf.P + To.Cf.P) * 0.5;
		const double EMid = (Ctrl->GetShot().Cf.P - Mid).GetAbsMax();
		TestTrue(*FString::Printf(TEXT("fly t=0.5: position = midpoint (err %.3g)"), EMid), EMid < kTol);
		TestTrue(TEXT("fly t=0.5: fov = midpoint"), FMath::Abs(Ctrl->GetShot().Fov - (From.Fov + To.Fov) * 0.5) < kTol);
		const double A1 = LookAngle(From.Cf, Ctrl->GetShot().Cf), A2 = LookAngle(Ctrl->GetShot().Cf, To.Cf), A = LookAngle(From.Cf, To.Cf);
		TestTrue(*FString::Printf(TEXT("fly t=0.5: slerp, look angles %.6f = %.6f (their sum >= total %.6f: the look vector also rolls)"), A1, A2, A), FMath::Abs(A1 - A2) < 1e-6 && A1 + A2 >= A - 1e-9 && A1 < A);
		TestTrue(TEXT("fly t=0.5: rotation stays orthonormal"), FMath::Abs(FVector::DotProduct(Ctrl->GetShot().Cf.RightVector(), Ctrl->GetShot().Cf.UpVector())) < kTol && FMath::Abs(Ctrl->GetShot().Cf.UpVector().Size() - 1.0) < kTol);
		Ctrl->Step(1.0); // t = 1
		TestFalse(TEXT("fly t=1: finished"), Ctrl->IsFlying());
		TestTrue(TEXT("fly t=1: position = to"), (Ctrl->GetShot().Cf.P - To.Cf.P).GetAbsMax() < kTol);
		TestTrue(TEXT("fly t=1: rotation = to"), FrameAxisError(Ctrl->GetShot().Cf, To.Cf) < kTol);
		TestTrue(TEXT("fly t=1: fov = to"), FMath::Abs(Ctrl->GetShot().Fov - To.Fov) < kTol);
		TestTrue(TEXT("fly t=1: PS_Camera at ToUE(eye)"), Cam->GetActorLocation().Equals(PSConvert::ToUE(To.Cf.P), 1e-6));
		TestTrue(TEXT("fly t=1: focal length"), FMath::Abs(Cam->GetCineCameraComponent()->CurrentFocalLength - PSConvert::FocalLengthFromFov(To.Fov)) < 1e-3);
		AddInfo(FString::Printf(TEXT("View: fly overview -> eye: t=0 / t=0.5 / t=1 ok, midpoint error %.3g studs, slerp half angles %.6f / %.6f rad"), EMid, A1, A2));

		// ---- 4. spin
		const double SpinSpeed = 0.3;
		const double Dts[] = { 0.016, 0.033, 0.0167, 0.05, 0.02, 0.016, 0.1, 0.008, 0.033, 0.0125 };
		const FPSShot Base = Ctrl->GetShot();
		Ctrl->SetSpin(SpinSpeed);
		double SumDt = 0.0;
		for (const double Dt : Dts) { Ctrl->Step(Dt); SumDt += Dt; }
		const FPSCFrame Want = FPSCFrame::Angles(0.0, SpinSpeed * SumDt, 0.0).Mul(Base.Cf);
		const double ESp = (Ctrl->GetShot().Cf.P - Want.P).GetAbsMax(), ESa = FrameAxisError(Ctrl->GetShot().Cf, Want);
		TestTrue(*FString::Printf(TEXT("spin: position = Angles(0, spin*sum(dt), 0) * base (err %.3g studs)"), ESp), ESp < kTol);
		TestTrue(*FString::Printf(TEXT("spin: rotation (err %.3g)"), ESa), ESa < kTol);
		TestTrue(TEXT("spin: height and distance to the Y axis kept"), FMath::Abs(Ctrl->GetShot().Cf.P.Y - Base.Cf.P.Y) < kTol
			&& FMath::Abs(FVector2D(Ctrl->GetShot().Cf.P.X, Ctrl->GetShot().Cf.P.Z).Size() - FVector2D(Base.Cf.P.X, Base.Cf.P.Z).Size()) < kTol);
		// Direction: one small positive step. Roblox: (x, z) -> (x cos + z sin, -x sin + z cos), counter-clockwise seen from above (+Y looking down,
		// X right, -Z up on the screen). Unreal: ToUE(x, y, z) = (-z, x, y) K; seen from above X is up and Y right, counter-clockwise goes from Y towards X.
		{
			const FPSShot S0 = Ctrl->GetShot();
			Ctrl->Step(0.01);
			const FVector P0 = PSConvert::ToUE(S0.Cf.P), P1 = PSConvert::ToUE(Ctrl->GetShot().Cf.P);
			const double CrossUE = P0.X * P1.Y - P0.Y * P1.X; // < 0  <=>  counter-clockwise seen from above in UE (X up, Y right)
			TestTrue(*FString::Printf(TEXT("spin > 0 turns counter-clockwise seen from above in UE (cross %.4g < 0)"), CrossUE), CrossUE < 0.0);
			const FVector L0 = PSConvert::ToUEDir(S0.Cf.BackVector() * -1.0), L1 = PSConvert::ToUEDir(Ctrl->GetShot().Cf.BackVector() * -1.0);
			const double CrossLook = L0.X * L1.Y - L0.Y * L1.X;
			TestTrue(*FString::Printf(TEXT("the look direction turns the same way (cross %.4g < 0)"), CrossLook), CrossLook < 0.0);
			const FVector R0 = S0.Cf.P, R1 = Ctrl->GetShot().Cf.P; // Roblox: counter-clockwise seen from +Y: cross(P0, P1).Y > 0
			TestTrue(TEXT("spin > 0 in Roblox: cross(P0, P1).Y > 0 (counter-clockwise from above)"), FVector::CrossProduct(R0, R1).Y > 0.0);
		}
		AddInfo(FString::Printf(TEXT("View: spin %.2f rad/s over %.4f s (%d steps): position error %.3g, rotation error %.3g; positive spin = counter-clockwise from above in Roblox and UE"), SpinSpeed, SumDt, UE_ARRAY_COUNT(Dts), ESp, ESa));

		// ---- a second fly keeps spinning afterwards only through Spin (the sample): no fly while Spin runs
		Ctrl->SetSpin(0.0);
		FPSShot Top; APSViewController::ShotOf(Defaults, TEXT("top"), Top);
		Ctrl->FlyTo(TEXT("top"), 1.0);
		Ctrl->Step(5.0);
		TestTrue(TEXT("top view: camera at ToUE(top eye)"), Cam->GetActorLocation().Equals(PSConvert::ToUE(Top.Cf.P), 1e-6));
		TestTrue(TEXT("top view: looks down (UE forward Z = -1)"), FMath::Abs(Cam->GetActorForwardVector().Z + 1.0) < 1e-9);

		// ---- fly duration <= 0 is max(dur, 0.01) (main.client.ts), not "use the default": one 0.01 s step finishes it
		Ctrl->FlyTo(TEXT("overview"), 0.0);
		Ctrl->Step(0.01);
		TestFalse(TEXT("FlyTo(dur 0): finished after one 0.01 s step"), Ctrl->IsFlying());
		TestTrue(TEXT("FlyTo(dur 0): at overview"), (Ctrl->GetShot().Cf.P - Overview.Cf.P).GetAbsMax() < kTol);
		Ctrl->FlyTo(TEXT("eye"), -5.0);
		TestTrue(TEXT("FlyTo(dur -5): flying"), Ctrl->IsFlying());
		Ctrl->Step(0.01);
		TestFalse(TEXT("FlyTo(dur -5): finished after one 0.01 s step"), Ctrl->IsFlying());
		Ctrl->FlyTo(TEXT("overview")); // default duration (1 s): not finished after 0.5 s, finished after 1 s
		Ctrl->Step(0.5);
		TestTrue(TEXT("FlyTo(view): the default duration DefaultFlyDuration = 1 s"), Ctrl->IsFlying());
		Ctrl->Step(0.5);
		TestFalse(TEXT("FlyTo(view): finished after 1 s"), Ctrl->IsFlying());

		// ---- ShotOfView with a scene whose parameters are not the defaults (D = 180): the overview eye depends on D
		APSSceneActor* SceneA = World->SpawnActor<APSSceneActor>();
		if (TestNotNull(TEXT("scene actor"), SceneA))
		{
			SceneA->D = 180.0;
			Ctrl->Scene = SceneA;
			FPSShot WithScene, Ref;
			FPSParams P = PSDefaults(Def); P.Add(TEXT("D"), 180.0);
			if (Def.Constrain) Def.Constrain(P);
			APSViewController::ShotOf(P, TEXT("overview"), Ref);
			TestTrue(TEXT("ShotOfView(scene D=180) works"), Ctrl->ShotOfView(TEXT("overview"), WithScene));
			TestTrue(TEXT("ShotOfView uses the scene parameters (= ShotOf with D=180)"), (WithScene.Cf.P - Ref.Cf.P).GetAbsMax() < kTol && FMath::Abs(WithScene.Fov - Ref.Fov) < kTol);
			TestTrue(TEXT("the overview eye depends on D (D=180 differs from the defaults)"), (WithScene.Cf.P - Overview.Cf.P).Size() > 1.0);
			AddInfo(FString::Printf(TEXT("View: overview eye default (%.1f, %.1f, %.1f) vs D=180 (%.1f, %.1f, %.1f)"), Overview.Cf.P.X, Overview.Cf.P.Y, Overview.Cf.P.Z, WithScene.Cf.P.X, WithScene.Cf.P.Y, WithScene.Cf.P.Z));
			Ctrl->Scene = nullptr;
			SceneA->Destroy();
		}

		// ---- free camera (key P): needs a game world with a player controller; in this scratch world it must do nothing (no pawn, still scripted).
		// The pawn behaviour (P twice = one pawn, FlyTo destroys it) can only be exercised in PIE, see the report.
		Ctrl->PlayerCamera();
		TestTrue(TEXT("PlayerCamera without a player controller: still scripted"), Ctrl->IsScripted());
		TestNull(TEXT("PlayerCamera without a player controller: no pawn"), Ctrl->GetFreePawn());
	}
	if (Cam) Cam->Destroy();
	if (Ctrl) Ctrl->Destroy();
	GEngine->DestroyWorldContext(World);
	World->DestroyWorld(false);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
