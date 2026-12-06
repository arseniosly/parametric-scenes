// Port of packages/scene-well/src/index.ts - keep in sync.
//
// Whole scene (tasks T3 + T4): constants, palette, GroundHeight, Build (Floor ... Figures, lights, beam, ground, info), Constrain, GetSceneDef (views, preview).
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

		/** JS Math.floor(V) as int32 (plain floor; the TS code adds the + 0.5 for rounding itself). */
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

	// Scene generator: Floor, Walls, Gates, Forest, Well, Hoist, Walkway, Rubble, Roots, Plants, Trees, Figures + lights, beam, ground, info.
	// Tunable by hand (changing breaks parity with TS; every number has a comment at its group):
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
		// rr(a, b): uniform number in [a, b) from the current stream (consumes exactly one Next()). Nothing to tune.
		auto Rr = [&E](double A, double B) { return E.Rr(A, B); };
		// chance(): raw uniform number in [0, 1) (consumes exactly one Next()); callers compare it with a probability themselves. Nothing to tune.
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

		// ---------------- Wall top height at angle a (for roots)
		// Returns the top of the wall segment that contains angle A (rad), or H + 1.4 when none does. Tunable: the 1.4 fallback (coping height).
		auto WallTopAt = [&](double A) -> double
		{
			A = PS::Ang(A);
			for (const FWallSeg& Sg : Segs)
			{
				const double D = PS::Ang(A - PS::Ang(Sg.A0));
				if (D <= Sg.A1 - Sg.A0) return Sg.Top;
			}
			return H + 1.4;
		};

		// Frame with only a position (TS: `new CF(p)`). Nothing to tune.
		auto CfAtVec = [](const FVector& V) -> FPSCFrame
		{
			FPSCFrame F;
			F.P = V;
			return F;
		};

		// ---------------- Forest floor outside (the courtyard is sunken below it)
		E.Use(TEXT("Forest"));
		{
			// Tunable: ring radii offsets 13/25/45/80/170 (from R), slab length 10, depth Ht - 6 outside the gate zone.
			const double Radii[6] = { R + T, R + 13.0, R + 25.0, R + 45.0, R + 80.0, R + 170.0 };
			TArray<double> Gs(Gates, 3);
			Gs.Sort();
			for (int32 K = 0; K < 5; K++)
			{
				E.Reseed({ "Forest", K + 1 });
				const double R0 = Radii[K], R1 = Radii[K + 1];
				const bool bInner = R1 <= R + 25.01, bDeep = R0 <= R + 25.01;
				const double Y0 = bDeep ? -0.6 : Ht - 6.0;
				TArray<TPair<double, double>> Ivs;
				if (bInner)
				{
					for (int32 I = 0; I < 3; I++) Ivs.Emplace(Gs[I] + HaT, Gs[(I + 1) % 3] - HaT + (I == 2 ? TAU : 0.0));
				}
				else Ivs.Emplace(0.0, TAU);
				for (const TPair<double, double>& Iv : Ivs)
				{
					const double Sv = Iv.Key, En = Iv.Value;
					const int32 N = FMath::Max(3, FloorI(((En - Sv) * (R0 + R1)) / 2.0 / 10.0 + 0.5));
					for (int32 J = 0; J < N; J++)
					{
						const double A0 = Sv + ((En - Sv) * J) / N, A1 = Sv + ((En - Sv) * (J + 1)) / N;
						// one even colour (the tiling does not show); variety comes from the oval patches below
						const FPSStyle St = Mix(S("grass", 0.015), "grass2", 0.35);
						E.Sector(R0, R1, A0, A1, Y0, Ht + AltTop(K + 1, J, N), St);
					}
				}
			}
		}
		// Oval patches on the forest floor: earth, dark and light grass (flattened spheres sunk into the ground)
		{
			// Patch kinds with weights 0.4 / 0.35 / 0.25. TS keeps them as lazily evaluated closures {w, f}: f() runs only for the picked
			// kind, AFTER the rr()/chance() calls of the loop body, so the style is built here on demand in the same order.
			// Tunable: weights, mix ranges (rr args) and base colours (changing them breaks parity with TS).
			const double KindW[3] = { 0.4, 0.35, 0.25 };
			// PatchStyle: builds the style of one forest-floor patch kind (0 earth, 1 dark grass, 2 light grass). Tunable: per-kind mix ranges and base colours (changing them breaks parity with TS).
			auto PatchStyle = [&](int32 Kind) -> FPSStyle
			{
				// Each branch: S(...) first, then rr(...) (TS argument order), then mix, then the material override.
				if (Kind == 0)
				{
					const FPSStyle Base = S("earth");
					const double Tt = Rr(0.05, 0.3);
					FPSStyle St = Mix(Base, "moss", Tt);
					St.M = EPSMaterial::Ground;
					return St;
				}
				if (Kind == 1)
				{
					const FPSStyle Base = S("grass", 0.03);
					const double Tt = Rr(0.15, 0.3);
					FPSStyle St = Mix(Base, "earth", Tt);
					St.M = EPSMaterial::Leafy;
					return St;
				}
				const FPSStyle Base = S("grass2", 0.03);
				const double Tt = Rr(0.2, 0.45);
				FPSStyle St = Mix(Base, "mossLight", Tt);
				St.M = EPSMaterial::Leafy;
				return St;
			};
			const double Reach = Limits::DMax / 2.0 + T + 46.0;
			for (int32 I = 1; I <= 220; I++)
			{
				E.Reseed({ "Patch", I });
				const double A = Rr(0.0, TAU);
				const double Off = 2.0 + FMath::Pow(Rr(0.0, 1.0), 1.3) * (Reach - (Limits::DMin / 2.0 + T));
				const double Rad = R + T + Off;
				int32 Pick = 0;
				double Acc = 0.0;
				const double Roll = Chance();
				for (int32 Kd = 0; Kd < 3; Kd++)
				{
					Acc += KindW[Kd];
					if (Roll <= Acc) { Pick = Kd; break; }
				}
				const double Sx = Rr(9.0, 20.0); // TS: `const sx = rr(9,20), sz = rr(5,11)` - left to right
				const double Sz = Rr(5.0, 11.0);
				const double Yaw = Rr(0.0, UE_DOUBLE_PI);
				const FPSStyle St = PatchStyle(Pick);
				bool bNearGate = false;
				for (const double Gt : Gates)
				{
					if (FMath::Abs(PS::Adiff(A, Gt)) < HaT * 1.6 + 10.0 / Rad && Off - FMath::Max(Sx, Sz) / 2.0 < 22.0) { bNearGate = true; break; }
				}
				if (!bNearGate && Off - FMath::Max(Sx, Sz) / 2.0 > 0.6)
				{
					const double Hh = Rr(1.4, 2.0);
					const int32 Idx = E.Part(CfAtVec(PS::Polar(A, Rad, Ht + 0.62 - Hh / 2.0)).Mul(FPSCFrame::Angles(0.0, Yaw, 0.0)), FVector(Sx, Hh, Sz), St, EPSShape::Ball, true, TEXT("Patch"));
					E.Prims[Idx].Size = FVector(Sx, Hh, Sz); // flattened ellipsoid
				}
			}
		}

		// ---------------- Well: shaft, rim, cap stones, carved band, step, water
		E.Use(TEXT("Well"));
		{
			// Tunable: 24 slabs around, shaft depth SH -52, course heights, 18 cap stones, cap height 3.95.
			const int32 N = 24;
			const double SH = -52.0;
			const double Courses[5][2] = { { SH, -36.0 }, { -36.0, -24.0 }, { -24.0, -14.0 }, { -14.0, -6.0 }, { -6.0, 0.0 } };
			for (int32 I = 0; I < N; I++)
			{
				const double A0 = (static_cast<double>(I) / N) * TAU, A1 = (static_cast<double>(I + 1) / N) * TAU;
				for (int32 Ci = 0; Ci < 5; Ci++) E.Sector(Wr, RWO, A0, A1, Courses[Ci][0], Courses[Ci][1], E.Dim(S("stoneDamp"), 0.55 + Ci * 0.11));
				E.Sector(Wr, RWO, A0, A1, 0.0, 3.2 + (I % 2 == 0 ? 0.12 : 0.0), S("stone"));
				if (I % 2 == 0) E.Sector(RWO, RWO + 0.3, A0 + 0.03, A1 - 0.03, 1.2, 2.3, S("coping", 0.03));
				E.Sector(RWO, RWO + 1.4, A0, A1, -0.6, 0.5 + (I % 2 == 0 ? 0.07 : 0.0), S("plinth"));
			}
			const int32 Nc = 18;
			for (int32 I = 0; I < Nc; I++)
			{
				const double A0 = (static_cast<double>(I) / Nc) * TAU + 0.012, A1 = (static_cast<double>(I + 1) / Nc) * TAU - 0.012;
				const double Top = 3.95 + (I % 2 == 0 ? 0.12 : 0.0) + Rr(-0.03, 0.03);
				FPSStyle Cs;
				if (I % 5 == 2)
				{
					const FPSStyle Base = S("coping");
					Cs = Mix(Base, "moss", 0.5);
				}
				else Cs = S("coping");
				E.Sector(Wr - 0.35, RWO + 0.35, A0, A1, 3.2, Top, Cs);
			}
			FPSStyle WaterSt;
			WaterSt.C = FVector(5.0 / 255.0, 26.0 / 255.0, 24.0 / 255.0);
			WaterSt.M = EPSMaterial::Neon;
			const int32 Water = E.Cyl(FPSCFrame::At(0.0, SH - 1.0, 0.0), Wr + 0.01, Wr + 0.01, 1.2, WaterSt, true);
			E.Prims[Water].Name = TEXT("Water");
		}

		// ---------------- Wooden hoist (left of the well, seen from the main gate)
		E.Use(TEXT("Hoist"));
		{
			// Tunable: post height 17, pulley height 16.8, offsets from the well (rWO + 4.5), bucket position and sizes.
			const double Hx = -(RWO + 4.5), Bx = -(Wr - 2.5), Top = 17.0, Py = 16.8;
			for (const double Z : { -2.6, 2.6 })
			{
				E.Box(FPSCFrame::At(Hx, Top / 2.0, Z), 1.1, Top, 1.1, S("wood"));
				E.Box(FPSCFrame::At(Hx - 0.2, 0.15, Z), 5.0, 0.9, 1.0, S("woodDark"));
				E.Seg(FVector(Hx - 2.4, 0.4, Z), FVector(Hx, 7.0, Z), 0.35, 0.35, S("wood"), 0.2);
			}
			E.Box(FPSCFrame::At(Hx, Top + 0.55, 0.0), 1.1, 1.1, 7.0, S("woodDark"));
			E.Box(FPSCFrame::At((Hx - 2.0 + Bx + 0.6) / 2.0, Top + 1.6, 0.0), Bx + 0.6 - (Hx - 2.0), 1.0, 1.0, S("wood"));
			for (const double Z : { -0.8, 0.8 }) E.Seg(FVector(Hx, 11.0, Z), FVector(Hx + 5.0, Top + 1.1, Z), 0.3, 0.3, S("woodDark"), 0.2);
			E.Box(FPSCFrame::At(Bx, Py + 0.2, 0.55), 0.6, 2.2, 0.2, S("iron"));
			E.Box(FPSCFrame::At(Bx, Py + 0.2, -0.55), 0.6, 2.2, 0.2, S("iron"));
			E.Seg(FVector(Bx, Py, -0.3), FVector(Bx, Py, 0.3), 1.0, 1.0, S("woodDark"));
			E.Seg(FVector(Bx + 1.0, Py, 0.0), FVector(Bx + 1.0, 7.1, 0.0), 0.16, 0.16, S("rope"), 0.0, true);
			E.Seg(FVector(Bx - 1.0, Py, 0.0), FVector(Hx + 0.2, 5.3, 0.0), 0.16, 0.16, S("rope"), 0.0, true);
			E.Seg(FVector(Hx, 4.5, -2.05), FVector(Hx, 4.5, 2.05), 0.8, 0.8, S("woodGrey"));
			E.Box(FPSCFrame::At(Hx, 4.5, 3.35), 0.4, 2.6, 0.4, S("iron"));
			E.Seg(FVector(Hx, 3.3, 3.35), FVector(Hx - 1.4, 3.3, 3.35), 0.18, 0.18, S("wood"));
			const double BxC = Bx + 1.0; // bucket over the shaft
			E.Cyl(FPSCFrame::At(BxC, 4.6, 0.0), 0.95, 1.2, 1.7, S("woodGrey"));
			E.Cyl(FPSCFrame::At(BxC, 4.85, 0.0), 1.16, 1.16, 0.25, S("iron"), true);
			E.Cyl(FPSCFrame::At(BxC, 5.9, 0.0), 1.24, 1.24, 0.22, S("iron"), true);
			E.Seg(FVector(BxC - 1.1, 6.3, 0.0), FVector(BxC, 7.1, 0.0), 0.08, 0.08, S("iron"), 0.0, true);
			E.Seg(FVector(BxC + 1.1, 6.3, 0.0), FVector(BxC, 7.1, 0.0), 0.08, 0.08, S("iron"), 0.0, true);
		}

		// ---------------- Broken timber walkway along the east wall
		E.Use(TEXT("Walkway"));
		{
			// Tunable: deck height 14, angular span -15..60 deg, broken section 14..31 deg, post step 9, plank step 1.45, 6 debris boards.
			const double Deck = 14.0, A0 = -15.0 * D2R, A1 = 60.0 * D2R;
			const double B0 = 14.0 * D2R, B1 = 31.0 * D2R;
			// InBrk: true if polar angle A (rad) lies inside the railing gap (B0..B1), where no posts/rails are placed. Tunable: B0/B1 above.
			auto InBrk = [&](double A) -> bool { return A > B0 && A < B1; };
			// YawCF: frame at point P turned about Y by -A, so a post/rail faces along the arc at angle A. Tunable: the angle sign/offset (parity-critical).
			auto YawCF = [&](const FVector& P, double A) -> FPSCFrame { return CfAtVec(P).Mul(FPSCFrame::Angles(0.0, -A, 0.0)); };
			const int32 NPost = FloorI(((A1 - A0) * (R - 6.5)) / 9.0 + 0.5);
			for (int32 I = 0; I <= NPost; I++)
			{
				const double A = A0 + ((A1 - A0) * I) / NPost;
				const FVector P = PS::Polar(A, R - 6.5, 0.0);
				if (InBrk(A))
				{
					E.Box(YawCF(FVector(P.X, 3.0, P.Z), A), 1.2, 6.0, 1.2, S("wood"));
					E.Box(YawCF(FVector(P.X, 6.4, P.Z), A).Mul(FPSCFrame::Angles(0.0, 0.0, 0.5)), 1.0, 1.4, 1.0, S("woodGrey"));
				}
				else
				{
					E.Box(YawCF(FVector(P.X, (Deck - 0.4) / 2.0, P.Z), A), 1.2, Deck - 0.4, 1.2, S("wood"));
					E.Seg(PS::Polar(A, R - 6.3, Deck - 5.0), PS::Polar(A, R - 0.2, Deck - 0.8), 0.3, 0.3, S("woodDark"), 0.1);
					if (I % 2 == 0) E.Box(YawCF(PS::Polar(A, R - 6.6, Deck + 2.1), A), 0.6, 3.4, 0.6, S("wood"));
				}
			}
			const int32 Nj = NPost * 2;
			for (int32 I = 0; I < Nj; I++)
			{
				const double C0 = A0 + ((A1 - A0) * I) / Nj, C1 = A0 + ((A1 - A0) * (I + 1)) / Nj, Cm = (C0 + C1) / 2.0;
				if (InBrk(Cm)) continue;
				const double Rad = I % 2 == 0 ? 0.4 : 0.43;
				const double JoistR[2] = { R - 6.2, R - 1.8 };
				for (const double Rj : JoistR) E.Seg(PS::Polar(C0, Rj, Deck - 0.72), PS::Polar(C1, Rj, Deck - 0.72), Rad, Rad, S("woodDark"), 0.15);
				const double JointR = I % 2 == 0 ? 0.22 : 0.25;
				E.Seg(PS::Polar(C0, R - 6.6, Deck + 3.6), PS::Polar(C1, R - 6.6, Deck + 3.6), JointR, JointR, S("wood"), 0.1);
			}
			const int32 NP = FloorI(((A1 - A0) * (R - 3.4)) / 1.45 + 0.5);
			for (int32 I = 0; I < NP; I++)
			{
				const double A = A0 + ((A1 - A0) * (I + 0.5)) / NP;
				if (InBrk(A) || FMath::Abs(A - B0) < 0.03 || FMath::Abs(A - B1) < 0.03) continue;
				const FVector P = PS::Polar(A, R - 3.2, Deck - 0.2 + ((I * 7) % 3) * 0.02);
				E.Box(YawCF(P, A), 7.0, 0.35, 1.2, S(I % 3 != 0 ? "wood" : "woodGrey", 0.1));
			}
			const double EdgeA[2] = { B0 - 0.012, B1 + 0.012 };
			for (const double A : EdgeA)
			{
				E.Box(YawCF(PS::Polar(A, R - 0.3, Deck - 0.2), A).Mul(FPSCFrame::Angles(0.0, 0.0, -1.05)).Mul(FPSCFrame::At(-3.4, 0.0, 0.0)), 6.8, 0.35, 1.2, S("woodGrey"));
			}
			E.Reseed({ "WalkwayDebris" });
			for (int32 I = 0; I < 6; I++)
			{
				// TS: `const a = rr(..), r = rr(..), yaw = rr(..), tilt = rr(..)` - left to right
				const double A = Rr(B0, B1);
				const double Rd = Rr(R - 11.0, R - 3.0);
				const double Yaw = Rr(0.0, 3.14);
				const double Tilt = Rr(-0.08, 0.08);
				const double Len = Rr(5.0, 7.0);
				E.Box(CfAtVec(PS::Polar(A, Rd, 0.2 + I * 0.12)).Mul(FPSCFrame::Angles(0.0, Yaw, 0.0)).Mul(FPSCFrame::Angles(0.0, 0.0, Tilt)), Len, 0.35, 1.2, S("woodGrey"));
			}
			E.Box(CfAtVec(PS::Polar(22.0 * D2R, R - 8.0, 0.5)).Mul(FPSCFrame::Angles(0.0, 1.1, 0.0)).Mul(FPSCFrame::Angles(0.0, 0.0, 0.12)), 9.0, 0.8, 0.8, S("woodDark"));
		}

		// ---------------- Rubble (sunk into the floor: never floating, no coplanar faces)
		E.Use(TEXT("Rubble"));
		// One rubble heap: Cnt stones scattered around angle AdDeg (deg) at radius R0 + one big coping slab. Tunable: spread +-5, +-3..3.5, stone sizes, tilt +-0.18.
		auto Rubble = [&](double AdDeg, double R0, int32 Cnt)
		{
			E.Reseed({ "Rubble", AdDeg });
			const double A = AdDeg * D2R;
			for (int32 K = 0; K < Cnt; K++)
			{
				const double Ai = A + (Rr(-5.0, 5.0) / R) * 1.6;
				const double Ri = R0 + Rr(-3.0, 3.5);
				const double Sx = Rr(2.0, 4.5);
				const double Sy = Rr(1.3, 2.6);
				const double Sz = Rr(1.8, 3.6);
				const double Yaw = Rr(0.0, 3.14);
				const double Rx = Rr(-0.18, 0.18);
				const double Rz = Rr(-0.18, 0.18);
				const bool bWarm = Chance() < 0.3; // TS: chance() inside the S() argument, evaluated before S itself
				E.Box(CfAtVec(PS::Polar(Ai, Ri, Sy / 2.0 - 0.45)).Mul(FPSCFrame::Angles(0.0, Yaw, 0.0)).Mul(FPSCFrame::Angles(Rx, 0.0, 0.0)).Mul(FPSCFrame::Angles(0.0, 0.0, Rz)), Sx, Sy, Sz, S(bWarm ? "stoneWarm" : "rubble", 0.08));
			}
			E.Box(CfAtVec(PS::Polar(A + 2.0 / R, R0 + 1.0, 0.5)).Mul(FPSCFrame::Angles(0.0, -A + 0.5, 0.0)).Mul(FPSCFrame::Angles(0.0, 0.0, 0.16)), 6.2, 1.4, 5.2, S("coping"));
		};
		Rubble(250.0, R - 6.0, 7);
		Rubble(300.0, R - 5.5, 5);
		Rubble(140.0, R - 6.0, 6);

		// ---------------- Roots coming over the wall from the forest
		E.Use(TEXT("Roots"));
		// Root tube through the points Ps: a chain of cylinders whose radius goes from R0 to R1. Tunable: colour jitter 0.05, extension = radius * 0.5.
		auto Tube = [&](const TArray<FVector>& Ps, double R0, double R1)
		{
			const int32 N = Ps.Num();
			for (int32 I = 0; I < N - 1; I++)
			{
				const double Ra = R0 + ((R1 - R0) * I) / (N - 1), Rb = R0 + ((R1 - R0) * (I + 1)) / (N - 1);
				E.Seg(Ps[I], Ps[I + 1], Ra, Rb, S((I + 1) % 2 == 0 ? "root" : "root2", 0.05), Ra * 0.5, true);
			}
		};
		// One root: climbs the wall from the forest (angle AdDeg), goes over the top and down the inside face, with 2 side branches. Returns its final angle (rad).
		// Tunable: point spacing 3 (up) / 2.8 (down) / 2.5 (branches), sway +-0.6 / +-1.3 / +-0.8..2, radius ratios 0.3 / 0.55 / 0.2.
		auto Root = [&](double AdDeg, double Rad) -> double
		{
			E.Reseed({ "Root", AdDeg });
			double A = AdDeg * D2R;
			const double Top = WallTopAt(A);
			TArray<FVector> Pts;
			Pts.Add(PS::Polar(A + 0.02, R + 14.0, Ht + 0.1));
			Pts.Add(PS::Polar(A + 0.01, R + 9.0, Ht + 0.4));
			Pts.Add(PS::Polar(A, R + T + 0.6, Ht + 1.4));
			for (double Y = Ht + 4.0; Y < Top - 1.0; Y += 3.0) Pts.Add(PS::Polar(A + Rr(-0.6, 0.6) / R, R + T + 0.6, Y));
			Pts.Add(PS::Polar(A, R + T - 0.5, Top + 0.6));
			Pts.Add(PS::Polar(A, R + 1.2, Top + 0.6));
			Pts.Add(PS::Polar(A, R - 0.9, Top - 0.6));
			TArray<TPair<double, double>> Down;
			for (double Y = Top - 3.0; Y > 1.2; Y -= 2.8)
			{
				A += Rr(-1.3, 1.3) / R;
				Pts.Add(PS::Polar(A, Y < 2.8 ? R - 1.25 : R - 0.55, Y));
				Down.Emplace(A, Y);
			}
			Pts.Add(PS::Polar(A, R - 2.6, 0.3));
			Pts.Add(PS::Polar(A + Rr(-1.0, 1.0) / R, R - 5.0, 0.15));
			Tube(Pts, Rad, Rad * 0.3);
			for (int32 B = 0; B < 2; B++)
			{
				// TS: down[floor(down.length * rr(...))]; rr is consumed even when `down` is empty
				const double Pick = Rr(0.15, 0.55);
				const int32 Di = FloorI(Down.Num() * Pick);
				if (!Down.IsValidIndex(Di)) continue;
				double Ba = Down[Di].Key;
				const double By = Down[Di].Value;
				TArray<FVector> Bp;
				Bp.Add(PS::Polar(Ba, R - 0.55, By));
				const double Sgn = B == 1 ? 1.0 : -1.0;
				for (double Yy = By - 2.5; Yy > 0.8; Yy -= 2.5)
				{
					Ba += (Sgn * Rr(0.8, 2.0)) / R;
					Bp.Add(PS::Polar(Ba, Yy < 2.8 ? R - 1.2 : R - 0.5, Yy));
				}
				Bp.Add(PS::Polar(Ba, R - 2.5, 0.2));
				Tube(Bp, Rad * 0.55, Rad * 0.2);
			}
			return A;
		};
		TArray<double> RootA;
		{
			const double RootDeg[4] = { 235.0, 272.0, 160.0, 110.0 };
			for (const double Dg : RootDeg)
			{
				E.Reseed({ "RootSize", Dg });
				const double Rad = Rr(0.75, 0.95) * 1.3; // TS: rr() is an argument of root(), evaluated before root() reseeds
				RootA.Add(Root(Dg, Rad));
			}
		}

		// ---------------- Ferns and moss (damp edges, cracks, root bases)
		E.Use(TEXT("Plants"));
		int32 FernNo = 0;
		// One fern: 7..9 two-segment fronds around (X, Z), scale Sc. Tunable: scale x1.6, frond count 7+floor(chance*3), lengths 2.1..3.2, pitch 0.45..0.85.
		auto Fern = [&](double X, double Z, double Sc)
		{
			Sc *= 1.6;
			FernNo++;
			const double Y0 = 0.1 + (FernNo % 5) * 0.09;
			const int32 N = 7 + FloorI(Chance() * 3.0);
			const double Base = Rr(0.0, 6.28);
			const bool bFern1 = Chance() < 0.5; // TS: chance() is evaluated before S()
			const FPSStyle St = S(bFern1 ? "fern" : "fern2", 0.1);
			for (int32 I = 0; I < N; I++)
			{
				const double Yaw = Base + (static_cast<double>(I) / N) * TAU + Rr(-0.2, 0.2);
				const double Lf = Rr(2.1, 3.2) * Sc;
				const double Pitch = Rr(0.45, 0.85);
				const FPSCFrame M1 = FPSCFrame::At(X, Y0 + I * 0.05, Z).Mul(FPSCFrame::Angles(0.0, Yaw, 0.0)).Mul(FPSCFrame::Angles(0.0, 0.0, Pitch));
				E.Box(M1.Mul(FPSCFrame::At(Lf * 0.28, 0.0, 0.0)), Lf * 0.56, 0.18 + I * 0.015, 0.75 * Sc, St, true);
				const FPSCFrame M2 = M1.Mul(FPSCFrame::At(Lf * 0.54, 0.0, 0.0)).Mul(FPSCFrame::Angles(0.0, 0.0, -Pitch * 1.15));
				E.Box(M2.Mul(FPSCFrame::At(Lf * 0.24, 0.02 + I * 0.05, 0.0)), Lf * 0.5, 0.15 + I * 0.015, 0.6 * Sc, St, true);
			}
		};
		// Moss patch: 4 flat blocks scattered around (X, Z), scale Sc. Tunable: block count 4, spread +-1.5, sizes 2..3.6 / 1.6..3, thickness 0.5.
		auto MossPatch = [&](double X, double Z, double Sc)
		{
			for (int32 I = 0; I < 4; I++)
			{
				const double Ox = Rr(-1.5, 1.5) * Sc;
				const double Oz = Rr(-1.5, 1.5) * Sc;
				const double Yaw = Rr(0.0, 3.0);
				const double Sx = Rr(2.0, 3.6) * Sc;
				const double Sz = Rr(1.6, 3.0) * Sc;
				E.Box(FPSCFrame::At(X + Ox, 0.2 + I * 0.06, Z + Oz).Mul(FPSCFrame::Angles(0.0, Yaw, 0.0)), Sx, 0.5, Sz, S(I % 2 == 1 ? "moss" : "mossLight", 0.08), true);
			}
		};
		// Group of Cnt ferns + a moss patch around angle AdDeg (deg) at radius Rd, skipping paths. Key = optional stable seed key (empty = floor(ad*100+0.5), like TS `key ?? ...`).
		// Tunable: scatter +-3 (angle) / +-1.2 (radius), fern scale 0.9..1.25.
		auto FernGroup = [&](double AdDeg, double Rd, int32 Cnt, const FString& Key = FString())
		{
			if (!Key.IsEmpty()) E.Reseed({ "Fern", FPSKey(Key), Cnt });
			else E.Reseed({ "Fern", static_cast<int64>(FMath::FloorToDouble(AdDeg * 100.0 + 0.5)), Cnt });
			for (int32 K = 0; K < Cnt; K++)
			{
				const double A = AdDeg * D2R + Rr(-3.0, 3.0) / Rd;
				const double R2 = Rd + Rr(-1.2, 1.2);
				const FVector P = PS::Polar(A, R2, 0.0);
				const double Sc = Rr(0.9, 1.25);
				if (!OnPath(R2, A)) Fern(P.X, P.Z, Sc);
			}
			const FVector P = PS::Polar(AdDeg * D2R, Rd, 0.0);
			if (!OnPath(Rd, AdDeg * D2R)) MossPatch(P.X, P.Z, 1.0);
		};
		for (int32 I = 0; I < RootA.Num(); I++) FernGroup(RootA[I] / D2R, R - 3.2, 3, FString::Printf(TEXT("root%d"), I + 1));
		FernGroup(258.0, R - 11.0, 2);
		FernGroup(150.0, R - 3.0, 3);
		FernGroup(305.0, R - 3.4, 2);
		FernGroup(175.0, R - 3.0, 2);
		FernGroup(10.0, R - 3.0, 2);
		FernGroup(40.0, RWO + 2.6, 3);
		FernGroup(298.0, RWO + 2.6, 2);
		FernGroup(232.0, RWO + 2.6, 2);

		// ---------------- Trees beyond the wall
		E.Use(TEXT("Trees"));
		{
			// Tunable: clear zone around the spot (240 deg, 0.3 rad, up to R+110) and the view line (0.55 rad, up to R+85), 34 trees, conifer chance 0.55.
			const double SpotA = 240.0 * D2R;
			const double Sight = FMath::Atan2(1.95, 1.55);
			// Leaf style: dark -> light by Tt (clamped 0..1); one S() inside. Tunable: jitter 0.08.
			auto LeafSt = [&](double Tt) -> FPSStyle
			{
				FPSStyle St = Mix(S("canopy", 0.08), "canopy2", FMath::Min(1.0, FMath::Max(0.0, Tt)));
				St.M = EPSMaterial::Leafy;
				return St;
			};
			// Broadleaf: tapered trunk, 2-3 branches, crown of one big ball + 6 around + a light top. Tunable: trunk radius 1.3..1.7, crown offsets h*0.2, sizes d0*0.55..0.75.
			auto Broadleaf = [&](const FVector& P, double Hh)
			{
				const FVector C = PSV3::Add(P, FVector(0.0, Hh * 0.68, 0.0));
				{
					const double Rt = Rr(1.3, 1.7); // TS: rr() is an earlier argument than S()
					E.Seg(P, C, Rt, 0.8, S("trunk"));
				}
				const int32 Nb = 2 + FloorI(Chance() * 2.0);
				const double Ba = Rr(0.0, TAU);
				for (int32 B = 1; B <= Nb; B++)
				{
					const double Aa = Ba + (static_cast<double>(B) / Nb) * TAU + Rr(-0.4, 0.4);
					const double FromK = Rr(0.42, 0.52);
					const FVector From = PSV3::Add(P, FVector(0.0, Hh * FromK, 0.0));
					const double ToK = Rr(-0.02, 0.06);
					const FVector To = PSV3::Add(C, FVector(FMath::Cos(Aa) * Hh * 0.2, Hh * ToK, FMath::Sin(Aa) * Hh * 0.2));
					E.Seg(From, To, 0.55, 0.35, S("trunk"), 0.3);
				}
				const double D0 = Hh * Rr(0.4, 0.46);
				E.Ball(C, D0, LeafSt(0.35));
				const double Ka = Rr(0.0, TAU);
				for (int32 K = 1; K <= 6; K++)
				{
					const double Aa = Ka + (static_cast<double>(K) / 6.0) * TAU + Rr(-0.3, 0.3);
					const double Up = K % 2 == 0 ? Rr(0.05, 0.18) : Rr(-0.12, 0.02);
					const FVector O = PSV3::Add(C, FVector(FMath::Cos(Aa) * Hh * 0.2, Hh * Up, FMath::Sin(Aa) * Hh * 0.2));
					const double Dd = D0 * Rr(0.55, 0.75);
					E.Ball(O, Dd, LeafSt(0.15 + Up * 3.0));
				}
				const double Dt = D0 * Rr(0.55, 0.65);
				const double Jx = Rr(-1.0, 1.0); // TS: array literal [rr(-1,1), d0*0.42, rr(-1,1)] is evaluated before leafSt()
				const double Jz = Rr(-1.0, 1.0);
				E.Ball(PSV3::Add(C, FVector(Jx, D0 * 0.42, Jz)), Dt, LeafSt(0.9));
			};
			// Conifer: trunk to the tip and 7 thin tiers with gaps, lighter toward the top. Tunable: 7 tiers, base radius 6.5..8.5, tier offset 0..0.35.
			auto Conifer = [&](const FVector& P, double Hh, double MaxRad)
			{
				{
					const double Rt = Rr(1.1, 1.4); // TS: rr() is an earlier argument than S()
					E.Seg(P, PSV3::Add(P, FVector(0.0, Hh * 0.97, 0.0)), Rt, 0.5, S("trunk"));
				}
				const int32 N = 7;
				const double Rb = Rr(6.5, 8.5);
				const double Base = FMath::Min(Rb, MaxRad - 0.9);
				const double Step = (Hh * 0.68) / N;
				const double Yaw = Rr(0.0, TAU);
				for (int32 K = 0; K < N; K++)
				{
					const double Tt = static_cast<double>(K) / (N - 1);
					const double Rad = Base * (1.0 - Tt * 0.82) + 0.5;
					const double Y = P.Y + Hh * 0.24 + K * Step;
					const double O = Rr(0.0, 0.35);
					E.Cyl(FPSCFrame::At(P.X + FMath::Cos(Yaw + K * 2.1) * O, Y, P.Z + FMath::Sin(Yaw + K * 2.1) * O), Rad, Rad, Step * 0.78, LeafSt(0.05 + Tt * 0.85));
				}
				const double Tip = Base * 0.22 + 0.6;
				E.Ball(FVector(P.X, P.Y + Hh * 0.24 + N * Step + Tip * 0.2, P.Z), Tip * 2.0, LeafSt(1.0));
			};
			int32 Placed = 0, Guard = 0;
			while (Placed < 34 && Guard < 400)
			{
				Guard++;
				E.Reseed({ "Tree", Guard });
				const double A = Rr(0.0, TAU);
				const double Rad = Rr(R + 12.0, R + 95.0);
				bool bSkip = (FMath::Abs(PS::Adiff(A, SpotA)) < 0.3 && Rad < R + 110.0) || (FMath::Abs(PS::Adiff(A, Sight)) < 0.55 && Rad < R + 85.0);
				for (const double Gt : Gates)
				{
					if (FMath::Abs(PS::Adiff(A, Gt)) < HaT * 1.4 && Rad < R + 27.0) bSkip = true;
				}
				if (bSkip) continue;
				const FVector P = PS::Polar(A, Rad, Ht - 0.3);
				const double Hh = Rr(26.0, 46.0);
				if (Chance() < 0.55) Conifer(P, Hh, Rad - (R + T) - 1.5);
				else Broadleaf(P, Hh * 0.85);
				Placed++;
			}
		}

		// ---------------- Scale figures (R15 size, 5.25 studs)
		E.Use(TEXT("Figures"));
		{
			// Four scale dummies (no RNG; palette colours are taken as is). Tunable: positions/yaws in the calls below, body proportions in Figure.
			const FPSStyle Leg = GetPalette().FindChecked(TEXT("figLeg")), Body = GetPalette().FindChecked(TEXT("fig")), Head = GetPalette().FindChecked(TEXT("figHead"));
			// Figure: one scale dummy (2 legs, torso, 2 arms, head) with feet at (X, Y0, Z), turned by Yaw (rad). Tunable: body proportions in the E.Box/E.Cyl calls.
			auto Figure = [&](double X, double Y0, double Z, double Yaw)
			{
				const FPSCFrame M = FPSCFrame::At(X, Y0, Z).Mul(FPSCFrame::Angles(0.0, Yaw, 0.0));
				for (const double Sg : { -1.0, 1.0 })
				{
					E.Box(M.Mul(FPSCFrame::At(Sg * 0.5, 1.0, 0.0)), 0.95, 2.0, 1.0, Leg, true);
					E.Box(M.Mul(FPSCFrame::At(Sg * 1.5, 3.0, 0.0)), 1.0, 2.0, 1.0, Body, true);
				}
				E.Box(M.Mul(FPSCFrame::At(0.0, 3.0, 0.0)), 2.0, 2.0, 1.0, Body, true);
				E.Cyl(M.Mul(FPSCFrame::At(0.0, 4.05, 0.0)), 0.6, 0.6, 1.2, Head, true);
			};
			Figure(-11.0, 0.0, R - 15.0, 0.5);
			FVector P = PS::Polar(65.0 * D2R, RWO + 4.0, 0.0);
			Figure(P.X, 0.0, P.Z, 2.4);
			P = PS::Polar(-2.0 * D2R, R - 3.6, 13.975);
			Figure(P.X, P.Y, P.Z, -1.6);
			P = PS::Polar(205.0 * D2R, R - 6.0, 0.0);
			Figure(P.X, 0.0, P.Z, 0.9);
		}

		// ---------------- Warm beam (spotlight + visible shaft) and teal glow from the shaft
		// Tunable: spot azimuth 240 deg, distance R*1.75, height 1.9*(H+2)+22, spot target (0, 0.5, 0), light colours/brightness/range, beam widths (wr+5)*2*0.3/0.92.
		const double Sa = 240.0 * D2R;
		const double SDist = R * 1.75, SpotH = 1.9 * (H + 2.0) + 22.0;
		const FVector SpotPos(SDist * FMath::Cos(Sa), SpotH, SDist * FMath::Sin(Sa));
		const FVector SpotT(0.0, 0.5, 0.0);
		const FVector Sd = PSV3::Unit(PSV3::Sub(SpotT, SpotPos));
		const double SLen = PSV3::Len(PSV3::Sub(SpotT, SpotPos));
		FPSSceneOutput Out;
		Out.Prims = MoveTemp(E.Prims);

		FPSLight Spot;
		Spot.Kind = EPSLightKind::Spot;
		Spot.Pos = PSV3::Sub(SpotT, PSV3::Mul(Sd, 58.0));
		Spot.Dir = Sd;
		Spot.Color = PS::Hex(TEXT("#ffc482"));
		Spot.Brightness = 6.0;
		Spot.Range = 60.0;
		Spot.Angle = (2.0 * FMath::Atan((Wr + 6.0) / 58.0)) / D2R;
		Spot.Shadows = true;
		Spot.Group = TEXT("Light");
		Spot.Name = TEXT("WarmSpot");
		Out.Lights.Add(Spot);
		FPSLight Teal;
		Teal.Kind = EPSLightKind::Point;
		Teal.Pos = FVector(0.0, -40.0, 0.0);
		Teal.Color = PS::Hex(TEXT("#28dcc3"));
		Teal.Brightness = 1.6;
		Teal.Range = 30.0;
		Teal.Group = TEXT("Light");
		Teal.Name = TEXT("TealGlow");
		Out.Lights.Add(Teal);

		FPSBeam Beam;
		Beam.From = PSV3::Add(SpotPos, PSV3::Mul(Sd, SLen * 0.3));
		Beam.To = SpotT;
		Beam.W0 = (Wr + 5.0) * 2.0 * 0.3;
		Beam.W1 = (Wr + 5.0) * 2.0 * 0.92;
		Beam.Color = PS::Hex(TEXT("#ffcd8c"));
		Beam.Name = TEXT("WarmBeam");
		Out.Beams.Add(Beam);

		FPSGroundRing Ground;
		Ground.Y = Ht;
		Ground.Inner = FMath::Max(R, Limits::DMax / 2.0) + T + 2.5;
		Ground.Outer = Limits::DMax / 2.0 + 168.0;
		Out.Ground = Ground;

		Out.Info.Add(TEXT("parts"), static_cast<double>(Out.Prims.Num()));
		Out.Info.Add(TEXT("R"), R);
		Out.Info.Add(TEXT("H"), H);
		Out.Info.Add(TEXT("D"), Dm);
		Out.Info.Add(TEXT("W"), W);
		Out.Info.Add(TEXT("Ht"), Ht);
		Out.Info.Add(TEXT("ringW"), RingOut - RingIn);
		return Out;
	}

	// Slider constraint: the well must fit inside the courtyard. Tunable: 28.4 (minimum ring width around the well, same constant as in Build).
	void Constrain(FPSParams& P)
	{
		const double MaxW = FMath::FloorToDouble(2.0 * (P.FindChecked(TEXT("D")) / 2.0 - 28.4));
		double& W = P.FindChecked(TEXT("W"));
		if (W > MaxW) W = MaxW;
	}

	// The scene definition: id, title, 3 slider params, constrain, build, 9 camera views and the preview script.
	// Tunable by hand: all numbers below (also change them in TS, else the views/preview parity test fails).
	const FPSSceneDef& GetSceneDef()
	{
		static FPSSceneDef Def;
		static bool bBuilt = false;
		if (bBuilt) return Def;
		bBuilt = true;

		Def.Id = TEXT("well-sanctuary");
		Def.Title = TEXT("Well Sanctuary");
		// Slider definitions: key, label, min, max, step, default, unit.
		auto AddParam = [](TArray<FPSParamDef>& Arr, const TCHAR* Key, const TCHAR* Label, double Mn, double Mx, double Step, double Dflt, const TCHAR* Unit)
		{
			FPSParamDef P;
			P.Key = Key; P.Label = Label; P.Min = Mn; P.Max = Mx; P.Step = Step; P.Default = Dflt; P.Unit = Unit;
			Arr.Add(P);
		};
		AddParam(Def.Params, TEXT("H"), TEXT("Wall height"), 36.0, 64.0, 1.0, 44.0, TEXT("studs"));
		AddParam(Def.Params, TEXT("D"), TEXT("Courtyard diameter"), 90.0, 180.0, 2.0, 120.0, TEXT("studs"));
		AddParam(Def.Params, TEXT("W"), TEXT("Well diameter"), 12.0, 36.0, 1.0, 22.0, TEXT("studs"));
		Def.Constrain = [](FPSParams& P) { Constrain(P); };
		Def.Build = [](const FPSParams& P) { return Build(P); };

		// Camera views (same numbers in every engine): eye/target in studs (Roblox axes), vertical fov in degrees.
		auto AddView = [](TArray<FPSViewDef>& Arr, const TCHAR* Id, const TCHAR* Label, TFunction<FPSViewPose(const FPSParams&)> Get)
		{
			FPSViewDef V;
			V.Id = Id; V.Label = Label; V.Get = MoveTemp(Get);
			Arr.Add(MoveTemp(V));
		};
		// Pose: packs eye, target and vertical fov (degrees) into an FPSViewPose. Nothing to tune.
		auto Pose = [](const FVector& Eye, const FVector& Target, double Fov) -> FPSViewPose
		{
			FPSViewPose P;
			P.Eye = Eye; P.Target = Target; P.Fov = Fov;
			return P;
		};
		AddView(Def.Views, TEXT("overview"), TEXT("Overview"), [Pose](const FPSParams& P)
		{
			const double R = P.FindChecked(TEXT("D")) / 2.0, H = P.FindChecked(TEXT("H"));
			return Pose(FVector(R * 1.55, R * 1.75 + H * 0.6, R * 1.95), FVector(0.0, 2.0, -R * 0.06), 42.0);
		});
		AddView(Def.Views, TEXT("eye"), TEXT("Eye level"), [Pose](const FPSParams& P)
		{
			const double R = P.FindChecked(TEXT("D")) / 2.0;
			return Pose(FVector(-3.0, 4.6, R - 9.0), FVector(1.5, 7.2, -R * 0.55), 62.0);
		});
		AddView(Def.Views, TEXT("banner"), TEXT("Banner 4:1"), [Pose](const FPSParams& P)
		{
			const double R = P.FindChecked(TEXT("D")) / 2.0, H = P.FindChecked(TEXT("H"));
			return Pose(FVector(-R * 0.18, H * 0.62, R * 0.93), FVector(R * 0.03, H * 0.16, -R * 0.32), 42.0);
		});
		AddView(Def.Views, TEXT("top"), TEXT("Top-down"), [Pose](const FPSParams& P)
		{
			const double R = P.FindChecked(TEXT("D")) / 2.0;
			return Pose(FVector(0.0, 1100.0, 0.01), FVector(0.0, 0.0, 0.0), (2.0 * FMath::Atan((R + 14.0) / 1100.0)) / PS::D2R);
		});
		AddView(Def.Views, TEXT("court"), TEXT("Courtyard"), [Pose](const FPSParams& P)
		{
			const double R = P.FindChecked(TEXT("D")) / 2.0, H = P.FindChecked(TEXT("H")), A = 150.0 * PS::D2R;
			return Pose(FVector(FMath::Cos(A) * R * 0.78, 7.0, FMath::Sin(A) * R * 0.78), FVector(0.0, H * 0.32, 0.0), 72.0);
		});
		AddView(Def.Views, TEXT("well"), TEXT("Well"), [Pose](const FPSParams&)
		{
			return Pose(FVector(34.0, 28.0, 44.0), FVector(0.0, 0.0, 0.0), 48.0);
		});
		AddView(Def.Views, TEXT("wellLow"), TEXT("Well, low"), [Pose](const FPSParams& P)
		{
			const double R = P.FindChecked(TEXT("D")) / 2.0, H = P.FindChecked(TEXT("H"));
			return Pose(FVector(-6.0, 4.5, P.FindChecked(TEXT("W")) / 2.0 + 7.0), FVector(0.0, H * 0.55, -R), 70.0);
		});
		AddView(Def.Views, TEXT("walkway"), TEXT("Walkway"), [Pose](const FPSParams& P)
		{
			const double R = P.FindChecked(TEXT("D")) / 2.0, A = 40.0 * PS::D2R;
			return Pose(FVector(FMath::Cos(A) * (R - 5.0), 20.0, FMath::Sin(A) * (R - 5.0)), FVector(-R * 0.15, 3.0, -R * 0.1), 62.0);
		});
		AddView(Def.Views, TEXT("storm"), TEXT("Storm"), [Pose](const FPSParams& P)
		{
			const double R = P.FindChecked(TEXT("D")) / 2.0, H = P.FindChecked(TEXT("H"));
			return Pose(FVector(R * 2.4, H * 1.6 + 20.0, R * 2.2), FVector(0.0, H + 20.0, 0.0), 58.0);
		});

		// Auto-preview script. Tunable: durations (seconds), target values of the sliders, spin speeds. Storm/strike steps drive APSStormActor (T13: the controller switches the storm and strikes).
		// StepView: appends a "fly to view" step (View id, duration Dur seconds, spin speed Spin). Tunable: arguments at the call sites.
		auto StepView = [](TArray<FPSPreviewStep>& Arr, const TCHAR* View, double Dur, double Spin)
		{
			FPSPreviewStep St;
			St.Kind = EPSPreviewStepKind::View; St.View = View; St.Dur = Dur; St.Spin = Spin;
			Arr.Add(St);
		};
		// StepWait: appends a pause of Dur seconds. Tunable: Dur at the call sites.
		auto StepWait = [](TArray<FPSPreviewStep>& Arr, double Dur)
		{
			FPSPreviewStep St;
			St.Kind = EPSPreviewStepKind::Wait; St.Dur = Dur;
			Arr.Add(St);
		};
		// StepParam: appends a step moving slider Key to value To over Dur seconds. Tunable: arguments at the call sites.
		auto StepParam = [](TArray<FPSPreviewStep>& Arr, const TCHAR* Key, double To, double Dur)
		{
			FPSPreviewStep St;
			St.Kind = EPSPreviewStepKind::Param; St.Key = Key; St.To = To; St.Dur = Dur;
			Arr.Add(St);
		};
		// StepToggle: appends an instant on/off switch step for toggle Key.
		auto StepToggle = [](TArray<FPSPreviewStep>& Arr, const TCHAR* Key, bool bOn)
		{
			FPSPreviewStep St;
			St.Kind = EPSPreviewStepKind::Toggle; St.Key = Key; St.bOn = bOn;
			Arr.Add(St);
		};
		// StepStrike: appends a lightning-strike step (T13: one strike of APSStormActor).
		auto StepStrike = [](TArray<FPSPreviewStep>& Arr)
		{
			FPSPreviewStep St;
			St.Kind = EPSPreviewStepKind::Strike;
			Arr.Add(St);
		};
		TArray<FPSPreviewStep>& Pv = Def.Preview;
		StepView(Pv, TEXT("overview"), 3.0, 0.08); StepWait(Pv, 4.0);
		StepParam(Pv, TEXT("D"), 168.0, 6.0); StepWait(Pv, 7.0);
		StepParam(Pv, TEXT("D"), 96.0, 6.5); StepWait(Pv, 7.5);
		StepParam(Pv, TEXT("D"), 120.0, 4.5); StepWait(Pv, 5.5);
		StepView(Pv, TEXT("court"), 3.5, -0.06); StepWait(Pv, 3.5);
		StepParam(Pv, TEXT("H"), 62.0, 5.0); StepWait(Pv, 6.0);
		StepParam(Pv, TEXT("H"), 38.0, 5.5); StepWait(Pv, 6.5);
		StepParam(Pv, TEXT("H"), 44.0, 4.0); StepWait(Pv, 5.0);
		StepView(Pv, TEXT("well"), 3.5, 0.1); StepWait(Pv, 3.5);
		StepParam(Pv, TEXT("W"), 34.0, 4.5); StepWait(Pv, 5.5);
		StepParam(Pv, TEXT("W"), 14.0, 5.0); StepWait(Pv, 6.0);
		StepParam(Pv, TEXT("W"), 22.0, 4.0); StepWait(Pv, 5.0);
		StepView(Pv, TEXT("wellLow"), 3.0, 0.0); StepWait(Pv, 5.0);
		StepView(Pv, TEXT("top"), 4.0, 0.06); StepWait(Pv, 7.0);
		StepView(Pv, TEXT("storm"), 4.5, 0.045); StepToggle(Pv, TEXT("storm"), true); StepWait(Pv, 8.0);
		StepStrike(Pv); StepWait(Pv, 4.0); StepStrike(Pv); StepWait(Pv, 4.0);
		StepView(Pv, TEXT("eye"), 4.0, 0.015); StepWait(Pv, 5.0); StepStrike(Pv); StepWait(Pv, 4.0);
		StepView(Pv, TEXT("walkway"), 3.5, 0.0); StepWait(Pv, 4.0); StepStrike(Pv); StepWait(Pv, 3.0);
		StepView(Pv, TEXT("banner"), 4.0, 0.02); StepWait(Pv, 4.0); StepStrike(Pv); StepWait(Pv, 4.0);
		StepToggle(Pv, TEXT("storm"), false); StepView(Pv, TEXT("overview"), 5.0, 0.07); StepWait(Pv, 10.0);
		return Def;
	}
}
