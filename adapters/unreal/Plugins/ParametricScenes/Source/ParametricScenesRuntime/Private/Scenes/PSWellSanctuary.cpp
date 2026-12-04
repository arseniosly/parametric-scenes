// Port of packages/scene-well/src/index.ts - keep in sync.
//
// PART 1 (task T3): constants, palette, GroundHeight and Build up to the end of the "Gates" group.
// The order of RNG calls (S(), Rr(), Chance(), Reseed()) is the contract: it must match the TS file line by
// line. C++ does not define the order in which function arguments are evaluated, so every place where two
// RNG-consuming calls appear in one TS expression is split into sequential statements here.
#include "Scenes/PSWellSanctuary.h"

namespace PSWell
{
	namespace
	{
		using PS::TAU;
		using PS::D2R;

		/** One palette entry of the TS `HEX` table: name, "#rrggbb", material. */
		struct FHexEntry
		{
			const char* Name;
			const char* Hex;
			EPSMaterial Mat;
		};

		/** One piece of the perimeter wall remembered for later features (roots use its top height). */
		struct FWallSeg
		{
			double A0;
			double A1;
			double Top;
		};

		/** Floor(x + 0.5)-style rounding helper: JS Math.floor to int32. */
		int32 FloorI(double V)
		{
			return static_cast<int32>(FMath::FloorToDouble(V));
		}
	}

	// Builds the palette from the HEX table once (TS: HEX + PALETTE loop). Manually changeable: the colours/materials below
	// (also tweak in TS, otherwise parity breaks).
	const TMap<FString, FPSStyle>& GetPalette()
	{
		static TMap<FString, FPSStyle> Palette;
		static bool bBuilt = false;
		if (!bBuilt)
		{
			static const FHexEntry Hex[] = {
				{ "stone", "#a9b3a6", EPSMaterial::Stone }, { "stoneWarm", "#c2b196", EPSMaterial::Stone }, { "stoneDamp", "#6f8a72", EPSMaterial::Stone },
				{ "coping", "#cfd2c0", EPSMaterial::Stone }, { "plinth", "#7f9479", EPSMaterial::Stone }, { "floor", "#a3a99a", EPSMaterial::Stone }, { "path", "#d6c7a4", EPSMaterial::Stone },
				{ "floorMoss", "#6fa93d", EPSMaterial::Stone }, { "floorDamp", "#7a8f80", EPSMaterial::Stone }, { "rubble", "#b1b6a8", EPSMaterial::Stone }, { "tunnel", "#3e4440", EPSMaterial::Stone },
				{ "moss", "#5fae2f", EPSMaterial::Grass }, { "mossLight", "#93d23c", EPSMaterial::Grass }, { "fern", "#4fc23a", EPSMaterial::Grass }, { "fern2", "#36a32c", EPSMaterial::Grass },
				{ "grass", "#5fbf3a", EPSMaterial::Leafy }, { "grass2", "#7ccf45", EPSMaterial::Leafy }, { "canopy", "#3cae46", EPSMaterial::Leafy }, { "canopy2", "#66c94a", EPSMaterial::Leafy },
				{ "earth", "#76603a", EPSMaterial::Ground },
				{ "wood", "#9a6236", EPSMaterial::Wood }, { "woodDark", "#6b4124", EPSMaterial::Wood }, { "woodGrey", "#a8876a", EPSMaterial::Wood }, { "trunk", "#6a4a32", EPSMaterial::Wood },
				{ "root", "#6a4a30", EPSMaterial::Wood }, { "root2", "#573c27", EPSMaterial::Wood },
				{ "iron", "#3a3f45", EPSMaterial::Metal }, { "rope", "#e0b36a", EPSMaterial::Fabric },
				{ "fig", "#d4683b", EPSMaterial::Plastic }, { "figLeg", "#3b4b6b", EPSMaterial::Plastic }, { "figHead", "#e3c39b", EPSMaterial::Plastic }, { "void", "#050606", EPSMaterial::Plastic },
			};
			for (const FHexEntry& H : Hex)
			{
				FPSStyle St;
				St.C = PS::Hex(FString(UTF8_TO_TCHAR(H.Hex)));
				St.M = H.Mat;
				Palette.Add(FString(UTF8_TO_TCHAR(H.Name)), St);
			}
			bBuilt = true;
		}
		return Palette;
	}

	// Forest floor height outside: max(H - max(9, H*0.26), GateH + 1). Tunable: 9 (min depth), 0.26 (depth share of H), +1 (clearance over the gates).
	double GroundHeight(double H)
	{
		return FMath::Max(H - FMath::Max(9.0, H * 0.26), GateH + 1.0);
	}

	// Scene generator, part 1: Floor, Walls, Gates. Tunable by hand (changing breaks parity with TS):
	//   28.4 (well/courtyard clamp), rimW 2.4 (well rim), 4.2/4.6 (slab size), 8 (wall module length), damageAt angles,
	//   ruin chance 0.22, door open angle 75 deg, arch voussoir count 9, tunnel length 25, bar angles 45/90/135.
	FPSSceneOutput Build(const FPSParams& Params)
	{
		const double H = Params.FindChecked(TEXT("H"));
		const double Dm = Params.FindChecked(TEXT("D"));
		double W = Params.FindChecked(TEXT("W"));
		W = FMath::Min(W, FMath::FloorToDouble(2.0 * (Dm / 2.0 - 28.4)));

		FPSEmitter E(GetPalette(), TMap<EPSMaterial, double>{ { EPSMaterial::Stone, 0.92 } });
		// S(name, j): palette style with brightness jitter (consumes one Next()); names are plain ASCII literals.
		auto S = [&E](const char* Name, double J = 0.07) { return E.S(FString(UTF8_TO_TCHAR(Name)), J); };
		// mix(style, name, t): blend toward a palette colour (no RNG).
		auto Mix = [&E](const FPSStyle& St, const char* Name, double Tt) { return E.Mix(St, FString(UTF8_TO_TCHAR(Name)), Tt); };
		auto Rr = [&E](double A, double B) { return E.Rr(A, B); };
		auto Chance = [&E]() { return E.Chance(); };

		const double R = Dm / 2.0;
		const double Wr = W / 2.0, RimW = 2.4;
		const double RWO = Wr + RimW;
		const double Ht = GroundHeight(H);
		double Gates[3];
		for (int32 I = 0; I < 3; I++) Gates[I] = GateDeg[I] * D2R;
		const double HwG = FMath::Atan(GateW / 2.0 / (R - 1.5));
		const double HaT = OpenW / 2.0 / (R + T);
		const double RingIn = RWO + 1.4, RingOut = RWO + 12.0;

		// Is (r, a) on a path: the ring around the well or a radial path to a gate. Tunable: ring width 1.4..12, path half-width 5.2.
		auto OnPath = [&](double Rad, double A) -> bool
		{
			if (Rad >= RingIn && Rad <= RingOut) return true;
			for (const double Gt : Gates)
			{
				const double D = PS::Adiff(A, Gt);
				if (FMath::Cos(D) > 0.0 && FMath::Abs(Rad * FMath::Sin(D)) < 5.2 && Rad > RWO) return true;
			}
			return false;
		};

		// Top of slab j in ring i of n: neighbours differ, so overlapping chords never z-fight. Tunable: 0.12 / 0.06 / 0.3 / -0.12 steps.
		auto AltTop = [](int32 I, int32 J, int32 N) -> double
		{
			const bool bOdd = I % 2 == 1;
			if (J == N - 1 && N % 2 == 1) return bOdd ? 0.3 : -0.12;
			return (J % 2 == 0 ? 0.12 : 0.0) + (bOdd ? 0.06 : 0.0);
		};

		// ---------------- Courtyard floor: rings of slabs (paths / moss / damp)
		E.Use(TEXT("Floor"));
		{
			const int32 Nr = FMath::Max(3, FloorI((R - RWO) / 4.2 + 0.5));
			const double Dr = (R - RWO) / Nr;
			for (int32 I = 0; I < Nr; I++)
			{
				const double R0 = RWO + I * Dr, R1 = R0 + Dr, Rm = (R0 + R1) / 2.0;
				const int32 N = FMath::Max(10, FloorI((TAU * Rm) / 4.6 + 0.5));
				E.Reseed({ "Floor", I });
				const double Off = (Chance() * TAU) / N;
				for (int32 J = 0; J < N; J++)
				{
					const double A0 = Off + (static_cast<double>(J) / N) * TAU, A1 = Off + (static_cast<double>(J + 1) / N) * TAU, Am = (A0 + A1) / 2.0;
					FPSStyle St;
					if (OnPath(Rm, Am)) St = S("path", 0.06);
					else if (R1 > R - 6.0 && Chance() < 0.55)
					{
						// mix(S("floor"), "floorMoss", rr(0.35, 0.8)): S first, then rr (TS argument order)
						const FPSStyle Base = S("floor");
						const double Tt = Rr(0.35, 0.8);
						St = Mix(Base, "floorMoss", Tt);
					}
					else if (R0 < RWO + 3.5) St = S("floorDamp");
					else
					{
						if (Chance() < 0.12)
						{
							const FPSStyle Base = S("floor");
							St = Mix(Base, "floorMoss", 0.4);
						}
						else St = S("floor", 0.09);
					}
					E.Sector(R0, R1, A0, A1, -0.6, AltTop(I, J, N), St);
				}
			}
		}

		// ---------------- Perimeter wall (modules, some ruined)
		E.Use(TEXT("Walls"));
		TArray<FWallSeg> Segs;
		const double DamageAtDeg[6] = { 240.0, 252.0, 228.0, 300.0, 140.0, 48.0 };
		double DamageAt[6];
		for (int32 I = 0; I < 6; I++) DamageAt[I] = DamageAtDeg[I] * D2R;
		int32 CopeAlt = 0;
		// Coping stone over a module; neighbours differ slightly in height (no flicker). Returns the new top height.
		// Tunable: 1.4 (coping height), 0.1 (alternation step), 0.6 (overhang).
		auto Coping = [&](double A0, double A1, double Y, bool bMossy, double Extra = 0.0) -> double
		{
			CopeAlt++;
			FPSStyle St;
			if (bMossy)
			{
				const FPSStyle Base = S("coping");
				St = Mix(Base, "moss", 0.45);
			}
			else St = S("coping");
			const double Hh = 1.4 + (CopeAlt % 2 == 0 ? 0.1 : 0.0) + Extra;
			E.Sector(R - 0.6, R + T + 0.6, A0, A1, Y, Y + Hh, St);
			return Y + Hh;
		};
		for (int32 I = 0; I < 3; I++)
		{
			const double Sa = Gates[I] + HwG;
			const double En = Gates[(I + 1) % 3] - HwG + (I == 2 ? TAU : 0.0);
			const int32 N = FMath::Max(2, FloorI(((En - Sa) * R) / 8.0 + 0.5));
			const double Da = (En - Sa) / N;
			for (int32 J = 0; J < N; J++)
			{
				const double A0 = Sa + J * Da, A1 = A0 + Da, Am = (A0 + A1) / 2.0;
				E.Reseed({ "Wall", I + 1, J });
				E.Sector(R, R + T, A0, A1, 0.0, 6.0, S("stoneDamp"));
				E.Sector(R - 0.8, R, A0, A1, 0.0, 2.2 + (J % 2 == 0 ? 0.08 : 0.0), S("plinth"));
				bool bForced = false;
				for (const double D : DamageAt)
				{
					if (FMath::Abs(PS::Adiff(Am, D)) < Da * 0.7) { bForced = true; break; }
				}
				if (bForced || Chance() < 0.22)
				{
					// ruined module: two halves of different height + a loose stone
					const double Split = A0 + Da * Rr(0.35, 0.65);
					const double HMin = Ht + 3.0;
					const double H1 = FMath::Max(HMin, H - Rr(3.0, 11.0));
					double H2 = FMath::Max(HMin, H - Rr(2.0, 8.0));
					if (FMath::Abs(H1 - H2) < 0.3) H2 += 0.6;
					E.Sector(R, R + T, A0, Split, 6.0, H1, S("stone"));
					E.Sector(R, R + T, Split, A1, 6.0, H2, S("stoneWarm"));
					if (Chance() < 0.7)
					{
						const double L0 = H1 < H2 ? A0 : Split;
						const double L1 = H1 < H2 ? Split : A1;
						const double Ly = H1 < H2 ? H1 : H2;
						const double Wd = (L1 - L0) * 0.4;
						const double B = L0 + (L1 - L0) * Rr(0.1, 0.5);
						const double Ytop = Ly + Rr(1.0, 2.2); // TS: rr(1, 2.2) is evaluated before S("stone")
						E.Sector(R + 0.6, R + T - 0.7, B, B + Wd, Ly - 0.3, Ytop, S("stone"));
					}
					Segs.Add(FWallSeg{ A0, Split, H1 });
					Segs.Add(FWallSeg{ Split, A1, H2 });
				}
				else
				{
					E.Sector(R, R + T, A0, A1, 6.0, H, S("stone"));
					const bool bMossy = Chance() < 0.3;
					const double Top = Coping(A0, A1, H, bMossy);
					Segs.Add(FWallSeg{ A0, A1, Top });
				}
				// pilaster on every second module joint
				if (J > 0 && J % 2 == 0)
				{
					const FWallSeg Last = Segs.Last();
					const FWallSeg Prev = Segs.Num() >= 2 ? Segs[Segs.Num() - 2] : Last;
					const double Ph = FMath::Min(Last.Top, Prev.Top) - 4.0;
					if (Ph > 10.0)
					{
						const double Wp = 1.5 / R, Wp2 = 2.0 / R;
						E.Sector(R - 1.6, R, A0 - Wp, A0 + Wp, 0.0, Ph, S("stone"));
						E.Sector(R - 2.1, R, A0 - Wp2, A0 + Wp2, Ph, Ph + 0.9, S("coping"));
					}
				}
			}
		}

		// ---------------- Gates: piers, arch (template), archivolt, doors, transom, tunnel
		E.Use(TEXT("Gates"));
		// Gate frame: X along the wall, Y up, Z outward. Gate at angle Th (rad), 1.5 studs inside the wall radius.
		auto GateFrame = [&](double Th) -> FPSCFrame
		{
			const double Rg = R - 1.5;
			return FPSCFrame::FromMatrix(FVector(Rg * FMath::Cos(Th), 0.0, Rg * FMath::Sin(Th)), FVector(FMath::Sin(Th), 0.0, -FMath::Cos(Th)), FVector(0.0, 1.0, 0.0), FVector(FMath::Cos(Th), 0.0, FMath::Sin(Th)));
		};
		// Door leaf: 5 boards + 3 iron straps + ring handle. Dir = 1 (left) / -1 (right).
		// Tunable: board count 5, strap heights 2.4/7.5/12.6, board thickness 0.72/0.8, handle position.
		auto Leaf = [&](const FPSCFrame& Mh, double Dir)
		{
			const double Bw = OpenW / 2.0 / 5.0;
			for (int32 B = 0; B < 5; B++)
			{
				const bool bOdd = B % 2 == 1;
				E.Box(Mh.Mul(FPSCFrame::At(Dir * (Bw * (B + 0.5)), (Spring - 0.3) / 2.0 + 0.01, bOdd ? 0.04 : 0.0)), Bw, Spring - 0.3, bOdd ? 0.72 : 0.8, S(bOdd ? "wood" : "woodDark", 0.08));
			}
			for (const double Y : { 2.4, 7.5, 12.6 }) E.Box(Mh.Mul(FPSCFrame::At((Dir * OpenW) / 4.0, Y, -0.47)), OpenW / 2.0 - 0.5, 0.6, 0.14, S("iron", 0.02));
			E.Box(Mh.Mul(FPSCFrame::At(Dir * (OpenW / 2.0 - 1.0), 7.5, -0.62)), 0.7, 0.9, 0.16, S("iron", 0.02));
			E.Seg(Mh.Point(FVector(Dir * (OpenW / 2.0 - 1.0), 7.0, -0.82)), Mh.Point(FVector(Dir * (OpenW / 2.0 - 1.0), 5.8, -0.9)), 0.14, 0.14, S("iron"), 0.0, true);
		};
		for (int32 Gi = 0; Gi < 3; Gi++)
		{
			const double Th = Gates[Gi];
			E.Reseed({ "Gate", Gi + 1 });
			const FPSCFrame M = GateFrame(Th);
			const FPSStyle Sc = S("stone", 0.04);
			const double Pw = (GateW - OpenW) / 2.0;
			for (const double Sx : { -1.0, 1.0 }) E.Box(M.Mul(FPSCFrame::At(Sx * (OpenW / 2.0 + Pw / 2.0), Spring / 2.0, GD / 2.0)), Pw, Spring, GD, Sc);
			E.Template(TEXT("arch-block"), M, Sc);
			// archivolt: 9 voussoirs + keystone on the courtyard face
			const FPSCFrame Mv = M.Mul(FPSCFrame::FromMatrix(FVector(0.0, Spring, 0.0), FVector(1.0, 0.0, 0.0), FVector(0.0, 0.0, -1.0), FVector(0.0, 1.0, 0.0)));
			for (int32 K = 0; K < 9; K++)
			{
				const double Va0 = UE_DOUBLE_PI - (K * UE_DOUBLE_PI) / 9.0 - 0.012;
				const double Va1 = UE_DOUBLE_PI - ((K + 1) * UE_DOUBLE_PI) / 9.0 + 0.012;
				const bool bKey = K == 4;
				E.Sector(ArchR, ArchR + (bKey ? 2.5 : 1.6), Va0, Va1, 0.0, bKey ? 0.8 : (K % 2 == 0 ? 0.45 : 0.6), S("coping", 0.05), &Mv);
			}
			for (const double Sx : { -1.0, 1.0 }) E.Box(M.Mul(FPSCFrame::At(Sx * (OpenW / 2.0 + Pw / 2.0 - 0.15), Spring - 0.4, GD / 2.0 - 0.35)), Pw + 0.7, 0.8, GD + 0.3, S("coping"));
			// doors: main (one leaf open), closed, broken (one leaf fell into the court)
			const FPSCFrame DoorL = FPSCFrame::At(-OpenW / 2.0, 0.0, ZC), DoorR = FPSCFrame::At(OpenW / 2.0, 0.0, ZC);
			if (Gi == 0)
			{
				Leaf(M.Mul(DoorL).Mul(FPSCFrame::Angles(0.0, -75.0 * D2R, 0.0)), 1.0);
				Leaf(M.Mul(DoorR), -1.0);
			}
			else if (Gi == 1)
			{
				Leaf(M.Mul(DoorL), 1.0);
				Leaf(M.Mul(DoorR), -1.0);
			}
			else
			{
				Leaf(M.Mul(FPSCFrame::At(-2.6, 0.42, -3.2)).Mul(FPSCFrame::Angles(0.0, 0.22, 0.0)).Mul(FPSCFrame::Angles(-UE_DOUBLE_PI / 2.0 + 0.05, 0.0, 0.0)).Mul(FPSCFrame::At(-OpenW / 4.0, -Spring / 2.0, 0.0)), 1.0);
				Leaf(M.Mul(DoorR).Mul(FPSCFrame::Angles(0.0, 22.0 * D2R, 0.0)).Mul(FPSCFrame::Angles(0.0, 0.0, -2.2 * D2R)), -1.0);
			}
			E.Template(TEXT("transom"), M, S("woodDark"));
			// iron bars of different thickness (faces never coincide)
			{
				const double BarDeg[3] = { 45.0, 90.0, 135.0 };
				for (int32 Bi = 0; Bi < 3; Bi++)
				{
					const double Th2 = 0.1 + (Bi + 1) * 0.1;
					E.Box(M.Mul(FPSCFrame::At(0.0, Spring, ZC - 0.3 - Th2 / 2.0)).Mul(FPSCFrame::Angles(0.0, 0.0, BarDeg[Bi] * D2R)).Mul(FPSCFrame::At(ArchR / 2.0 - 0.1, 0.0, 0.0)), ArchR - 0.4, 0.35, Th2, S("iron", 0.02), true);
				}
			}
			E.Box(M.Mul(FPSCFrame::At(0.0, Spring + 0.2, ZC - 0.3 - 0.25)), OpenW - 0.3, 0.4, 0.5, S("iron", 0.02), true);
			// tunnel behind the gate: floor, roof (+ mossy earth cap), dark end
			const double HaF = (OpenW / 2.0 + 0.6) / R;
			E.Sector(R, R + 25.0, Th - HaF, Th + HaF, -0.6, -0.05, S("tunnel"));
			const double CeilTop = FMath::Max(Ht, Apex + 1.2) - 0.25;
			E.Sector(R + T, R + 25.0, Th - HaT, Th + HaT, Apex, CeilTop, S("tunnel"));
			{
				// mix(S("earth"), "moss", 0.45) is the last argument: S is called once, no other RNG in the call
				const FPSStyle Cap = Mix(S("earth"), "moss", 0.45);
				E.Sector(R + T + 0.1, R + 24.9, Th - HaT * 0.99, Th + HaT * 0.99, CeilTop - 0.3, FMath::Max(CeilTop + 0.15, Ht + 0.45), Cap);
			}
			E.Sector(R + 24.1, R + 24.6, Th - HaT * 1.05, Th + HaT * 1.05, -0.5, Apex + 0.5, S("void", 0.0));
			// wall above the gate
			const double Ga0 = Th - HwG, Ga1 = Th + HwG;
			E.Sector(R, R + T, Ga0, Th, GateH - 0.5, H, S("stone"));
			E.Sector(R, R + T, Th, Ga1, GateH - 0.5, H, S("stoneWarm"));
			{
				const double Top0 = Coping(Ga0, Th, H, false, 0.25);
				Segs.Add(FWallSeg{ Ga0, Th, Top0 });
				const bool bMossy = Chance() < 0.4; // TS: chance() is evaluated before coping() runs
				const double Top1 = Coping(Th, Ga1, H, bMossy, 0.25);
				Segs.Add(FWallSeg{ Th, Ga1, Top1 });
			}
		}

		// T4: continue from e.use("Forest")
		FPSSceneOutput Out;
		Out.Prims = MoveTemp(E.Prims);
		return Out;
	}
}
