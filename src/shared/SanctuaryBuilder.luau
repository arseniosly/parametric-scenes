--[[
	SanctuaryBuilder — сборщик «Святилища забытого колодца».
	Порт blockout-превью (well-sanctuary-blockout.html) на Parts. 1 юнит = 1 стад.

	Вызов:  local model, info = Builder.build({H = 44, D = 120, W = 22}, assetsFolder)
	  H — высота стен, D — диаметр двора, W — диаметр колодца.
	  assetsFolder — ReplicatedStorage.SanctuaryAssets (шаблоны арки и фрамуги, сделаны CSG).
	Модель строится вне Workspace, Parent ставит вызывающий.
	Случайность с фиксированным seed: при тех же параметрах карта всегда одинаковая.
]]

local Builder = {}

Builder.Defaults = { H = 44, D = 120, W = 22 }
Builder.Limits = {
	H = { min = 36, max = 64, step = 1 },
	D = { min = 90, max = 180, step = 2 },
	W = { min = 12, max = 36, step = 1 },
}

-- Постоянные размеры ворот (не зависят от ползунков)
local OPEN_W, SPRING, ARCH_R = 14, 15, 7 -- ширина проёма, высота пят арки, радиус арки
local APEX = SPRING + ARCH_R
local GATE_W, T = 24, 5 -- ширина блока ворот, толщина стены
local GATE_H = APEX + 5
local GD = 1.5 + T -- глубина блока ворот (выступает на 1.5 во двор)
local ZC = GD - 1.5 -- плоскость дверей
Builder.Gate = { OPEN_W = OPEN_W, SPRING = SPRING, ARCH_R = ARCH_R, APEX = APEX, GATE_W = GATE_W, GATE_H = GATE_H, GD = GD, ZC = ZC }

local TAU, D2R = math.pi * 2, math.pi / 180
local GATE_DEG = { 90, 210, 330 } -- главный вход смотрит на +Z

-- Палитра (sRGB) и материалы. Меняй цвета здесь.
local HEX = {
	stone = "#a9b3a6", stoneWarm = "#c2b196", stoneDamp = "#6f8a72", coping = "#cfd2c0", plinth = "#7f9479",
	floor = "#a3a99a", path = "#d6c7a4", floorMoss = "#6fa93d", floorDamp = "#7a8f80",
	moss = "#5fae2f", mossLight = "#93d23c", wood = "#9a6236", woodDark = "#6b4124", woodGrey = "#a8876a",
	iron = "#3a3f45", rope = "#e0b36a", root = "#6a4a30", root2 = "#573c27", fern = "#4fc23a", fern2 = "#36a32c",
	earth = "#76603a", grass = "#5fbf3a", grass2 = "#7ccf45", trunk = "#6a4a32", canopy = "#3cae46", canopy2 = "#66c94a",
	tunnel = "#3e4440", rubble = "#b1b6a8", fig = "#d4683b", figLeg = "#3b4b6b", figHead = "#e3c39b", void = "#050606",
}
local PALC = {}
for k, v in HEX do
	PALC[k] = Color3.fromHex(v)
end
local Mat = Enum.Material
local MAT = {
	stone = Mat.Slate, stoneWarm = Mat.Slate, stoneDamp = Mat.Slate, coping = Mat.Slate, plinth = Mat.Slate,
	floor = Mat.Slate, path = Mat.Slate, floorMoss = Mat.Slate, floorDamp = Mat.Slate, rubble = Mat.Slate, tunnel = Mat.Slate,
	moss = Mat.Grass, mossLight = Mat.Grass, fern = Mat.Grass, fern2 = Mat.Grass, grass = Mat.Grass, grass2 = Mat.Grass,
	canopy = Mat.Grass, canopy2 = Mat.Grass, earth = Mat.Ground,
	wood = Mat.Wood, woodDark = Mat.Wood, woodGrey = Mat.Wood, trunk = Mat.Wood, root = Mat.Wood, root2 = Mat.Wood,
	iron = Mat.CorrodedMetal, rope = Mat.Fabric,
}

-- Состояние одной сборки
local rng = Random.new(1)
local cur = nil -- текущая папка, куда кладутся детали
local count = 0

-- Новый генератор с зерном из ключей (раздел, номер предмета...).
-- У каждого предмета своя случайность: при смене размеров декор не перемешивается,
-- а плавно едет вместе со стенами
local function reseed(...)
	local h = 20261126
	for _, v in { ... } do
		local s = tostring(v)
		for i = 1, #s do
			h = (h * 31 + s:byte(i)) % 2147483647
		end
		h = (h * 31 + 7) % 2147483647
	end
	rng = Random.new(h)
end

-- Случайное число из [a, b] (общий генератор сборки)
local function rr(a, b)
	return a + (b - a) * rng:NextNumber()
end

-- Случайное число из [0, 1)
local function chance()
	return rng:NextNumber()
end

-- Стиль детали {c = цвет, m = материал} из палитры с небольшим разбросом яркости j
local function S(name, j)
	j = (j or 0.07) * 0.6
	local f = 1 + (rng:NextNumber() - 0.5) * 2 * j
	if MAT[name] == Mat.Slate then
		f *= 0.92 -- фактура Slate чуть высветляет цвет, слегка приглушаем
	end
	local c = PALC[name]
	return { c = Color3.new(math.clamp(c.R * f, 0, 1), math.clamp(c.G * f, 0, 1), math.clamp(c.B * f, 0, 1)), m = MAT[name] or Mat.SmoothPlastic }
end

-- Смешать цвет стиля с цветом палитры name (материал остаётся от стиля)
local function mix(st, name, t)
	return { c = st.c:Lerp(PALC[name], t), m = st.m }
end

-- Затемнить стиль (f — множитель в линейном пространстве, как в HTML)
local function dim(st, f)
	f = f ^ (1 / 2.2)
	return { c = Color3.new(st.c.R * f, st.c.G * f, st.c.B * f), m = st.m }
end

-- Точка в полярных координатах: угол a (рад), радиус r, высота y
local function polar(a, r, y)
	return Vector3.new(r * math.cos(a), y, r * math.sin(a))
end

-- Угол в диапазон [0, 2π)
local function ang(a)
	return a % TAU
end

-- Знаковая разница углов a - b в диапазоне (-π, π]
local function adiff(a, b)
	local d = (a - b) % TAU
	if d > math.pi then
		d -= TAU
	end
	return d
end

-- Создать деталь. decor = true: без коллизии и без тени (мелкий декор)
local function part(cf, size, st, shape, decor)
	local p = Instance.new("Part")
	p.Anchored = true
	p.TopSurface = Enum.SurfaceType.Smooth
	p.BottomSurface = Enum.SurfaceType.Smooth
	if shape then
		p.Shape = shape
	end
	p.Size = Vector3.new(math.max(size.X, 0.05), math.max(size.Y, 0.05), math.max(size.Z, 0.05))
	p.CFrame = cf
	p.Color = st.c
	p.Material = st.m
	local big = math.max(size.X, size.Y, size.Z) > 2.5
	p.CastShadow = big and not decor
	if decor then
		p.CanCollide = false
		p.CanTouch = false
	end
	p.Parent = cur
	count += 1
	return p
end

-- Блок sx×sy×sz с центром в cf
local function box(cf, sx, sy, sz, st, decor)
	return part(cf, Vector3.new(sx, sy, sz), st, nil, decor)
end

-- Вертикальный цилиндр: основание в cf, высота h вверх, радиус = среднее rb и rt
local function cyl(cf, rb, rt, h, st, decor)
	local r = (rb + rt) / 2
	return part(cf * CFrame.new(0, h / 2, 0) * CFrame.Angles(0, 0, math.pi / 2), Vector3.new(h, 2 * r, 2 * r), st, Enum.PartType.Cylinder, decor)
end

-- Цилиндр-перекладина от точки p до q (радиус = среднее r0 и r1), ext — удлинение с обоих концов
local function seg(p, q, r0, r1, st, ext, decor)
	ext = ext or 0
	local d = q - p
	local L = d.Magnitude
	if L < 1e-3 then
		return nil
	end
	local u = d / L
	local mid = (p + q) / 2
	local up = math.abs(u.Y) > 0.95 and Vector3.xAxis or Vector3.yAxis
	local cf = CFrame.lookAt(mid, mid + u, up) * CFrame.Angles(0, math.pi / 2, 0)
	local r = math.max((r0 + r1) / 2, 0.12)
	return part(cf, Vector3.new(L + 2 * ext, 2 * r, 2 * r), st, Enum.PartType.Cylinder, decor)
end

-- Кусок кольца (как модуль стены/плита пола): радиусы r0..r1, углы a0..a1, высоты y0..y1.
-- Одна деталь: ширина = хорда по внешнему радиусу. frame — необязательная система координат.
local function sector(r0, r1, a0, a1, y0, y1, st, frame, decor)
	if a1 < a0 then
		a0, a1 = a1, a0
	end
	if y1 < y0 then
		y0, y1 = y1, y0
	end
	local am, da = (a0 + a1) / 2, a1 - a0
	local w = 2 * r1 * math.sin(da / 2)
	local rm = (r0 + r1) / 2
	local c, s = math.cos(am), math.sin(am)
	local cf = CFrame.fromMatrix(Vector3.new(rm * c, (y0 + y1) / 2, rm * s), Vector3.new(-s, 0, c), Vector3.yAxis)
	if frame then
		cf = frame * cf
	end
	return part(cf, Vector3.new(w, y1 - y0, r1 - r0), st, nil, decor)
end

-- Клон CSG-шаблона (арка/фрамуга) в систему координат ворот m
local function placeTemplate(tpl, m, st)
	local u = tpl:Clone()
	u.CFrame = m * tpl.CFrame
	u.UsePartColor = true
	u.Color = st.c
	u.Material = st.m
	u.Anchored = true
	u.Parent = cur
	count += 1
	return u
end

-- Главная функция: собирает всё святилище и возвращает (model, info)
function Builder.build(params, assets)
	params = params or {}
	local H = params.H or Builder.Defaults.H
	local Dm = params.D or Builder.Defaults.D
	local W = params.W or Builder.Defaults.W
	local maxW = math.floor(2 * (Dm / 2 - 28.4))
	if W > maxW then
		W = maxW
	end

	rng = Random.new(20261126)
	count = 0
	local model = Instance.new("Model")
	model.Name = "WellSanctuary"
	local folders = {}
	-- Переключить текущую папку (создаётся по требованию)
	local function use(name)
		local f = folders[name]
		if not f then
			f = Instance.new("Folder")
			f.Name = name
			f.Parent = model
			folders[name] = f
		end
		cur = f
		reseed(name) -- своя случайность у каждого раздела
	end

	local R = Dm / 2
	local wr, rimW = W / 2, 2.4
	local rWO = wr + rimW
	local Ht = math.max(H - math.max(9, H * 0.26), GATE_H + 1) -- высота лесной земли снаружи (двор утоплен)
	local gates = {}
	for i, d in GATE_DEG do
		gates[i] = d * D2R
	end
	local hwG = math.atan((GATE_W / 2) / (R - 1.5))
	local haT = (OPEN_W / 2) / (R + T)
	local ringIn, ringOut = rWO + 1.4, rWO + 12

	-- Лежит ли точка (r, a) на тропе: кольцо вокруг колодца или радиальная дорожка к воротам
	local function onPath(r, a)
		if r >= ringIn and r <= ringOut then
			return true
		end
		for _, gt in gates do
			local d = adiff(a, gt)
			if math.cos(d) > 0 and math.abs(r * math.sin(d)) < 5.2 and r > rWO then
				return true
			end
		end
		return false
	end

	-- Высота верха плиты j в кольце i из n плит: соседи по кольцу разнятся на 0.12,
	-- соседние кольца — минимум на 0.06 (иначе перекрытия хорд мерцают)
	local function altTop(i, j, n)
		local odd = i % 2 == 1
		if j == n - 1 and n % 2 == 1 then
			return odd and 0.3 or -0.12
		end
		return (j % 2 == 0 and 0.12 or 0) + (odd and 0.06 or 0)
	end

	---------------- Пол двора: кольца плит (цвет = тропы / мох / сырость)
	use("Floor")
	do
		local nr = math.max(3, math.floor((R - rWO) / 4.2 + 0.5))
		local dr = (R - rWO) / nr
		for i = 0, nr - 1 do
			local r0 = rWO + i * dr
			local r1 = r0 + dr
			local rm = (r0 + r1) / 2
			local n = math.max(10, math.floor(TAU * rm / 4.6 + 0.5))
			reseed("Floor", i)
			local off = chance() * TAU / n
			for j = 0, n - 1 do
				local a0 = off + j / n * TAU
				local a1 = off + (j + 1) / n * TAU
				local am = (a0 + a1) / 2
				local st
				if onPath(rm, am) then
					st = S("path", 0.06)
				elseif r1 > R - 6 and chance() < 0.55 then
					st = mix(S("floor"), "floorMoss", rr(0.35, 0.8))
				elseif r0 < rWO + 3.5 then
					st = S("floorDamp")
				else
					st = chance() < 0.12 and mix(S("floor"), "floorMoss", 0.4) or S("floor", 0.09)
				end
				-- соседние плиты на разной высоте, чтобы перекрытия хорд не мерцали
				local top = altTop(i, j, n)
				sector(r0, r1, a0, a1, -0.6, top, st)
			end
		end
	end

	---------------- Стена по периметру (модули, часть разрушена)
	use("Walls")
	local segs = {} -- {a0, a1, top} — верх стены по углу (для корней)
	local damageAt = {}
	for i, d in { 240, 252, 228, 300, 140, 48 } do
		damageAt[i] = d * D2R
	end
	local copeAlt = 0
	-- Карниз (верхний камень) над модулем; соседние чуть разной высоты против мерцания
	local function coping(a0, a1, y, mossy, extra)
		copeAlt += 1
		local st = mossy and mix(S("coping"), "moss", 0.45) or S("coping")
		local h = 1.4 + (copeAlt % 2 == 0 and 0.1 or 0) + (extra or 0)
		sector(R - 0.6, R + T + 0.6, a0, a1, y, y + h, st)
		return y + h
	end
	for i = 1, 3 do
		local s = gates[i] + hwG
		local e = gates[i % 3 + 1] - hwG + (i == 3 and TAU or 0)
		local n = math.max(2, math.floor((e - s) * R / 8 + 0.5))
		local da = (e - s) / n
		for j = 0, n - 1 do
			local a0 = s + j * da
			local a1 = a0 + da
			local am = (a0 + a1) / 2
			reseed("Wall", i, j)
			sector(R, R + T, a0, a1, 0, 6, S("stoneDamp"))
			sector(R - 0.8, R, a0, a1, 0, 2.2 + (j % 2 == 0 and 0.08 or 0), S("plinth"))
			local forced = false
			for _, d in damageAt do
				if math.abs(adiff(am, d)) < da * 0.7 then
					forced = true
				end
			end
			if forced or chance() < 0.22 then
				-- разрушенный модуль: две половины разной высоты + отколотый камень
				local split = a0 + da * rr(0.35, 0.65)
				local hMin = Ht + 3
				local h1 = math.max(hMin, H - rr(3, 11))
				local h2 = math.max(hMin, H - rr(2, 8))
				if math.abs(h1 - h2) < 0.3 then
					h2 += 0.6
				end
				sector(R, R + T, a0, split, 6, h1, S("stone"))
				sector(R, R + T, split, a1, 6, h2, S("stoneWarm"))
				if chance() < 0.7 then
					local l0, l1, ly
					if h1 < h2 then
						l0, l1, ly = a0, split, h1
					else
						l0, l1, ly = split, a1, h2
					end
					local w = (l1 - l0) * 0.4
					local b = l0 + (l1 - l0) * rr(0.1, 0.5)
					sector(R + 0.6, R + T - 0.7, b, b + w, ly - 0.3, ly + rr(1, 2.2), S("stone"))
				end
				table.insert(segs, { a0 = a0, a1 = split, top = h1 })
				table.insert(segs, { a0 = split, a1 = a1, top = h2 })
			else
				sector(R, R + T, a0, a1, 6, H, S("stone"))
				table.insert(segs, { a0 = a0, a1 = a1, top = coping(a0, a1, H, chance() < 0.3) })
			end
			-- пилястра на каждом втором стыке модулей
			if j > 0 and j % 2 == 0 then
				local last = segs[#segs]
				local prev = segs[#segs - 1] or last
				local ph = math.min(last.top, prev.top) - 4
				if ph > 10 then
					local w, w2 = 1.5 / R, 2 / R
					sector(R - 1.6, R, a0 - w, a0 + w, 0, ph, S("stone"))
					sector(R - 2.1, R, a0 - w2, a0 + w2, ph, ph + 0.9, S("coping"))
				end
			end
		end
	end

	---------------- Ворота: пилоны, арка (CSG), архивольт, двери, фрамуга, тоннель
	use("Gates")
	-- Система координат ворот: X вдоль стены, Y вверх, Z наружу (из двора)
	local function gateFrame(th)
		local r = R - 1.5
		return CFrame.fromMatrix(Vector3.new(r * math.cos(th), 0, r * math.sin(th)), Vector3.new(math.sin(th), 0, -math.cos(th)), Vector3.yAxis, Vector3.new(math.cos(th), 0, math.sin(th)))
	end
	-- Створка двери: 5 досок + 3 железные полосы + ручка-кольцо. dir = 1 (левая) / -1 (правая)
	local function leaf(mh, dir)
		local bw = OPEN_W / 2 / 5
		for b = 0, 4 do
			local odd = b % 2 == 1
			box(mh * CFrame.new(dir * (bw * (b + 0.5)), (SPRING - 0.3) / 2 + 0.01, odd and 0.04 or 0), bw, SPRING - 0.3, odd and 0.72 or 0.8, S(odd and "wood" or "woodDark", 0.08))
		end
		for _, y in { 2.4, 7.5, 12.6 } do
			box(mh * CFrame.new(dir * OPEN_W / 4, y, -0.47), OPEN_W / 2 - 0.5, 0.6, 0.14, S("iron", 0.02))
		end
		box(mh * CFrame.new(dir * (OPEN_W / 2 - 1.0), 7.5, -0.62), 0.7, 0.9, 0.16, S("iron", 0.02))
		seg(mh * Vector3.new(dir * (OPEN_W / 2 - 1.0), 7.0, -0.82), mh * Vector3.new(dir * (OPEN_W / 2 - 1.0), 5.8, -0.9), 0.14, 0.14, S("iron"), 0, true)
	end
	for gi, th in gates do
		reseed("Gate", gi)
		local m = gateFrame(th)
		local sc = S("stone", 0.04)
		local pw = (GATE_W - OPEN_W) / 2
		for _, sx in { -1, 1 } do
			box(m * CFrame.new(sx * (OPEN_W / 2 + pw / 2), SPRING / 2, GD / 2), pw, SPRING, GD, sc)
		end
		if assets then
			placeTemplate(assets.ArchBlock, m, sc)
		end
		-- архивольт: 9 клиньев + замковый камень на лицевой стороне
		local mv = m * CFrame.fromMatrix(Vector3.new(0, SPRING, 0), Vector3.xAxis, Vector3.new(0, 0, -1), Vector3.yAxis)
		for k = 0, 8 do
			local a0 = math.pi - k * math.pi / 9 - 0.012
			local a1 = math.pi - (k + 1) * math.pi / 9 + 0.012
			local key = k == 4
			sector(ARCH_R, ARCH_R + (key and 2.5 or 1.6), a0, a1, 0, key and 0.8 or (k % 2 == 0 and 0.45 or 0.6), S("coping", 0.05), mv)
		end
		-- импосты (полки на пятах арки)
		for _, sx in { -1, 1 } do
			box(m * CFrame.new(sx * (OPEN_W / 2 + pw / 2 - 0.15), SPRING - 0.4, GD / 2 - 0.35), pw + 0.7, 0.8, GD + 0.3, S("coping"))
		end
		-- двери: главные (одна створка открыта), закрытые, сломанные (одна упала во двор)
		local L0, R0 = CFrame.new(-OPEN_W / 2, 0, ZC), CFrame.new(OPEN_W / 2, 0, ZC)
		if gi == 1 then
			leaf(m * L0 * CFrame.Angles(0, -75 * D2R, 0), 1)
			leaf(m * R0, -1)
		elseif gi == 2 then
			leaf(m * L0, 1)
			leaf(m * R0, -1)
		else
			leaf(m * CFrame.new(-2.6, 0.42, -3.2) * CFrame.Angles(0, 0.22, 0) * CFrame.Angles(-math.pi / 2 + 0.05, 0, 0) * CFrame.new(-OPEN_W / 4, -SPRING / 2, 0), 1)
			leaf(m * R0 * CFrame.Angles(0, 22 * D2R, 0) * CFrame.Angles(0, 0, -2.2 * D2R), -1)
		end
		-- деревянная фрамуга (CSG) + железные прутья
		if assets then
			placeTemplate(assets.Transom, m, S("woodDark"))
		end
		-- прутья разной толщины: в местах пересечения лицевые грани не совпадают
		for bi, f in { 45, 90, 135 } do
			local th2 = 0.1 + bi * 0.1
			box(m * CFrame.new(0, SPRING, ZC - 0.3 - th2 / 2) * CFrame.Angles(0, 0, f * D2R) * CFrame.new(ARCH_R / 2 - 0.1, 0, 0), ARCH_R - 0.4, 0.35, th2, S("iron", 0.02), true)
		end
		box(m * CFrame.new(0, SPRING + 0.2, ZC - 0.3 - 0.25), OPEN_W - 0.3, 0.4, 0.5, S("iron", 0.02), true)
		-- тоннель за воротами: пол, потолок, тёмный конец
		local haF = (OPEN_W / 2 + 0.6) / R
		sector(R, R + 25, th - haF, th + haF, -0.6, -0.05, S("tunnel"))
		local ceilTop = math.max(Ht, APEX + 1.2) - 0.25
		sector(R + T, R + 25, th - haT, th + haT, APEX, ceilTop, S("tunnel"))
		-- земля с мхом на крыше тоннеля: сверху не видно тёмной плиты, когда трава-террейн убрана
		-- (верх на 0.15 выше самой высокой плиты леса Ht+0.3, края чуть внутри — грани не совпадают)
		sector(R + T + 0.1, R + 24.9, th - haT * 0.99, th + haT * 0.99, ceilTop - 0.3, math.max(ceilTop + 0.15, Ht + 0.45), mix(S("earth"), "moss", 0.45))
		sector(R + 24.1, R + 24.6, th - haT * 1.05, th + haT * 1.05, -0.5, APEX + 0.5, S("void", 0))
		-- стена над воротами
		local a0, a1 = th - hwG, th + hwG
		sector(R, R + T, a0, th, GATE_H - 0.5, H, S("stone"))
		sector(R, R + T, th, a1, GATE_H - 0.5, H, S("stoneWarm"))
		-- карнизы над воротами чуть выше соседних стеновых (иначе верхи совпадают)
		table.insert(segs, { a0 = a0, a1 = th, top = coping(a0, th, H, false, 0.25) })
		table.insert(segs, { a0 = th, a1 = a1, top = coping(th, a1, H, chance() < 0.4, 0.25) })
	end

	-- Высота верха стены по углу (для корней)
	local function wallTopAt(a)
		a = ang(a)
		for _, sg in segs do
			local d = ang(a - ang(sg.a0))
			if d <= sg.a1 - sg.a0 then
				return sg.top
			end
		end
		return H + 1.4
	end

	---------------- Лесная земля снаружи (двор утоплен ниже неё)
	use("Forest")
	do
		local radii = { R + T, R + 13, R + 25, R + 45, R + 80, R + 170 }
		local gs = table.clone(gates)
		table.sort(gs)
		for k = 1, #radii - 1 do
			reseed("Forest", k)
			local r0, r1 = radii[k], radii[k + 1]
			local inner = r1 <= R + 25.01
			local deep = r0 <= R + 25.01
			local y0 = deep and -0.6 or Ht - 6
			local ivs = { { 0, TAU } }
			if inner then
				ivs = {}
				for i = 1, 3 do
					table.insert(ivs, { gs[i] + haT, gs[i % 3 + 1] - haT + (i == 3 and TAU or 0) })
				end
			end
			for _, iv in ivs do
				local s, e = iv[1], iv[2]
				local n = math.max(3, math.floor((e - s) * (r0 + r1) / 2 / 10 + 0.5))
				for j = 0, n - 1 do
					local a0 = s + (e - s) * j / n
					local a1 = s + (e - s) * (j + 1) / n
					-- фактура для объёма: пышная трава (LeafyGrass) и пятна земли (Ground);
					-- у самой стены земли больше (там корни и осыпи)
					-- плиты одного ровного цвета (сетка не читается), разнообразие дают овальные пятна ниже
					local st = mix(S("grass", 0.015), "grass2", 0.35)
					st.m = Mat.LeafyGrass
					local top = Ht + altTop(k, j, n)
					sector(r0, r1, a0, a1, y0, top, st)
				end
			end
		end
	end

	---------------- Овальные пятна на лесной земле: земля, тёмная и светлая трава.
	-- Плоские эллипсоиды, утопленные в землю: сверху виден мягкий овал, грани не совпадают (поверхность кривая).
	-- Стоят от стены до края травы-террейна и двигаются вместе со стенами (отступ от стены постоянный)
	do
		local kinds = {
			{ w = 0.4, f = function() local s = mix(S("earth"), "moss", rr(0.05, 0.3)) s.m = Mat.Ground return s end },
			{ w = 0.35, f = function() local s = mix(S("grass", 0.03), "earth", rr(0.15, 0.3)) s.m = Mat.LeafyGrass return s end },
			{ w = 0.25, f = function() local s = mix(S("grass2", 0.03), "mossLight", rr(0.2, 0.45)) s.m = Mat.LeafyGrass return s end },
		}
		local gs = table.clone(gates)
		local reach = Builder.Limits.D.max / 2 + T + 46 -- до начала сплошной травы (полоса островков тоже в пятнах)
		local nPatch = 220 -- сколько пятен пробуем поставить (часть отсеивается у ворот и стены)
		for i = 1, nPatch do
			reseed("Patch", i)
			local a = rr(0, TAU)
			local off = 2 + rr(0, 1) ^ 1.3 * (reach - (Builder.Limits.D.min / 2 + T)) -- отступ от внешней грани стены
			local r = R + T + off
			local pick, acc, roll = kinds[1], 0, chance()
			for _, kd in kinds do
				acc += kd.w
				if roll <= acc then
					pick = kd
					break
				end
			end
			local sx, sz = rr(9, 20), rr(5, 11)
			local yaw = rr(0, math.pi)
			local st = pick.f()
			-- не ставим на крыши тоннелей у ворот и вплотную к стене
			local nearGate = false
			for _, gt in gs do
				if math.abs(adiff(a, gt)) < haT * 1.6 + 10 / r and off - math.max(sx, sz) / 2 < 22 then
					nearGate = true
				end
			end
			if not nearGate and off - math.max(sx, sz) / 2 > 0.6 then
				local h = rr(1.4, 2.0)
				local p = part(CFrame.new(polar(a, r, Ht + 0.62 - h / 2)) * CFrame.Angles(0, yaw, 0), Vector3.new(sx, h, sz), st, nil, true)
				p.Name = "Patch"
				p.CanQuery = false
				local mesh = Instance.new("SpecialMesh")
				mesh.MeshType = Enum.MeshType.Sphere
				mesh.Parent = p
			end
		end
	end

	---------------- Колодец: шахта, бортик, кольцо камней, резной пояс, ступень, вода
	use("Well")
	do
		local n, SH = 24, -52
		local courses = { { SH, -36 }, { -36, -24 }, { -24, -14 }, { -14, -6 }, { -6, 0 } }
		for i = 0, n - 1 do
			local a0, a1 = i / n * TAU, (i + 1) / n * TAU
			for ci, c in courses do
				sector(wr, rWO, a0, a1, c[1], c[2], dim(S("stoneDamp"), 0.55 + (ci - 1) * 0.11))
			end
			-- чередующиеся секции бортика заходят в камни-крышки: в щелях между камнями верхи не совпадают
			sector(wr, rWO, a0, a1, 0, 3.2 + (i % 2 == 0 and 0.12 or 0), S("stone"))
			if i % 2 == 0 then
				sector(rWO, rWO + 0.3, a0 + 0.03, a1 - 0.03, 1.2, 2.3, S("coping", 0.03)) -- резные панели
			end
			sector(rWO, rWO + 1.4, a0, a1, -0.6, 0.5 + (i % 2 == 0 and 0.07 or 0), S("plinth")) -- низкая ступень
		end
		local nc = 18
		for i = 0, nc - 1 do
			local a0 = i / nc * TAU + 0.012
			local a1 = (i + 1) / nc * TAU - 0.012
			sector(wr - 0.35, rWO + 0.35, a0, a1, 3.2, 3.95 + (i % 2 == 0 and 0.12 or 0) + rr(-0.03, 0.03), i % 5 == 2 and mix(S("coping"), "moss", 0.5) or S("coping"))
		end
		-- тёмная вода с бирюзовым свечением
		local water = cyl(CFrame.new(0, SH - 1, 0), wr + 0.01, wr + 0.01, 1.2, { c = Color3.fromRGB(5, 26, 24), m = Mat.Neon }, true)
		water.Name = "Water"
	end

	---------------- Деревянный ворот (слева от колодца, если смотреть от главного входа)
	use("Hoist")
	do
		local hx, bx, top, py = -(rWO + 4.5), -(wr - 2.5), 17, 16.8
		for _, z in { -2.6, 2.6 } do
			box(CFrame.new(hx, top / 2, z), 1.1, top, 1.1, S("wood"))
			box(CFrame.new(hx - 0.2, 0.15, z), 5, 0.9, 1.0, S("woodDark")) -- лежень
			seg(Vector3.new(hx - 2.4, 0.4, z), Vector3.new(hx, 7, z), 0.35, 0.35, S("wood"), 0.2) -- подкос
		end
		box(CFrame.new(hx, top + 0.55, 0), 1.1, 1.1, 7, S("woodDark")) -- поперечина
		box(CFrame.new((hx - 2 + bx + 0.6) / 2, top + 1.6, 0), (bx + 0.6) - (hx - 2), 1.0, 1.0, S("wood")) -- стрела
		for _, z in { -0.8, 0.8 } do
			seg(Vector3.new(hx, 11, z), Vector3.new(hx + 5, top + 1.1, z), 0.3, 0.3, S("woodDark"), 0.2)
		end
		box(CFrame.new(bx, py + 0.2, 0.55), 0.6, 2.2, 0.2, S("iron"))
		box(CFrame.new(bx, py + 0.2, -0.55), 0.6, 2.2, 0.2, S("iron"))
		seg(Vector3.new(bx, py, -0.3), Vector3.new(bx, py, 0.3), 1.0, 1.0, S("woodDark")) -- блок
		seg(Vector3.new(bx + 1.0, py, 0), Vector3.new(bx + 1.0, 7.1, 0), 0.16, 0.16, S("rope"), 0, true) -- верёвка к ведру
		seg(Vector3.new(bx - 1.0, py, 0), Vector3.new(hx + 0.2, 5.3, 0), 0.16, 0.16, S("rope"), 0, true) -- верёвка к барабану
		seg(Vector3.new(hx, 4.5, -2.05), Vector3.new(hx, 4.5, 2.05), 0.8, 0.8, S("woodGrey")) -- барабан
		box(CFrame.new(hx, 4.5, 3.35), 0.4, 2.6, 0.4, S("iron"))
		seg(Vector3.new(hx, 3.3, 3.35), Vector3.new(hx - 1.4, 3.3, 3.35), 0.18, 0.18, S("wood"))
		-- ведро над шахтой
		local bxC = bx + 1.0
		cyl(CFrame.new(bxC, 4.6, 0), 0.95, 1.2, 1.7, S("woodGrey"))
		cyl(CFrame.new(bxC, 4.85, 0), 1.16, 1.16, 0.25, S("iron"), true)
		cyl(CFrame.new(bxC, 5.9, 0), 1.24, 1.24, 0.22, S("iron"), true)
		seg(Vector3.new(bxC - 1.1, 6.3, 0), Vector3.new(bxC, 7.1, 0), 0.08, 0.08, S("iron"), 0, true)
		seg(Vector3.new(bxC + 1.1, 6.3, 0), Vector3.new(bxC, 7.1, 0), 0.08, 0.08, S("iron"), 0, true)
	end

	---------------- Разрушенный деревянный настил вдоль восточной стены
	use("Walkway")
	do
		local deck, a0, a1 = 14, -15 * D2R, 60 * D2R
		local b0, b1 = 14 * D2R, 31 * D2R
		-- попадает ли угол в провал настила
		local function inBrk(a)
			return a > b0 and a < b1
		end
		local nPost = math.floor((a1 - a0) * (R - 6.5) / 9 + 0.5)
		for i = 0, nPost do
			local a = a0 + (a1 - a0) * i / nPost
			local p = polar(a, R - 6.5, 0)
			if inBrk(a) then
				box(CFrame.new(p.X, 3, p.Z) * CFrame.Angles(0, -a, 0), 1.2, 6, 1.2, S("wood"))
				box(CFrame.new(p.X, 6.4, p.Z) * CFrame.Angles(0, -a, 0) * CFrame.Angles(0, 0, 0.5), 1.0, 1.4, 1.0, S("woodGrey"))
			else
				box(CFrame.new(p.X, (deck - 0.4) / 2, p.Z) * CFrame.Angles(0, -a, 0), 1.2, deck - 0.4, 1.2, S("wood"))
				seg(polar(a, R - 6.3, deck - 5), polar(a, R - 0.2, deck - 0.8), 0.3, 0.3, S("woodDark"), 0.1) -- подкос
				if i % 2 == 0 then
					box(CFrame.new(polar(a, R - 6.6, deck + 2.1)) * CFrame.Angles(0, -a, 0), 0.6, 3.4, 0.6, S("wood")) -- стойка перил
				end
			end
		end
		local nj = nPost * 2
		for i = 0, nj - 1 do
			local c0 = a0 + (a1 - a0) * i / nj
			local c1 = a0 + (a1 - a0) * (i + 1) / nj
			local cm = (c0 + c1) / 2
			if not inBrk(cm) then
				local rad = i % 2 == 0 and 0.4 or 0.43 -- чередуем радиус против мерцания на стыках
				for _, ry in { { R - 6.2, deck - 0.72 }, { R - 1.8, deck - 0.72 } } do
					seg(polar(c0, ry[1], ry[2]), polar(c1, ry[1], ry[2]), rad, rad, S("woodDark"), 0.15)
				end
				local rr2 = i % 2 == 0 and 0.22 or 0.25
				seg(polar(c0, R - 6.6, deck + 3.6), polar(c1, R - 6.6, deck + 3.6), rr2, rr2, S("wood"), 0.1) -- перила
			end
		end
		local nP = math.floor((a1 - a0) * (R - 3.4) / 1.45 + 0.5)
		for i = 0, nP - 1 do
			local a = a0 + (a1 - a0) * (i + 0.5) / nP
			if not inBrk(a) and math.abs(a - b0) >= 0.03 and math.abs(a - b1) >= 0.03 then
				local p = polar(a, R - 3.2, deck - 0.2 + ((i * 7) % 3) * 0.02)
				box(CFrame.new(p) * CFrame.Angles(0, -a, 0), 7.0, 0.35, 1.2, S(i % 3 ~= 0 and "wood" or "woodGrey", 0.1))
			end
		end
		-- доски, свисающие с краёв провала, и обломки внизу
		for _, ad in { { b0 - 0.012 }, { b1 + 0.012 } } do
			local a = ad[1]
			local p = polar(a, R - 0.3, deck - 0.2)
			box(CFrame.new(p) * CFrame.Angles(0, -a, 0) * CFrame.Angles(0, 0, -1.05) * CFrame.new(-3.4, 0, 0), 6.8, 0.35, 1.2, S("woodGrey"))
		end
		reseed("WalkwayDebris")
		for i = 0, 5 do
			local a = rr(b0, b1)
			local r = rr(R - 11, R - 3)
			local yaw = rr(0, 3.14)
			local tilt = rr(-0.08, 0.08)
			box(CFrame.new(polar(a, r, 0.2 + i * 0.12)) * CFrame.Angles(0, yaw, 0) * CFrame.Angles(0, 0, tilt), rr(5, 7), 0.35, 1.2, S("woodGrey"))
		end
		box(CFrame.new(polar(22 * D2R, R - 8, 0.5)) * CFrame.Angles(0, 1.1, 0) * CFrame.Angles(0, 0, 0.12), 9, 0.8, 0.8, S("woodDark"))
	end

	---------------- Завалы камней (утоплены в пол: не висят, нет совпадающих граней)
	use("Rubble")
	-- Группа обломков у угла ad (градусы) на радиусе r0 + упавший карнизный камень
	local function rubble(ad, r0, cnt)
		reseed("Rubble", ad)
		local a = ad * D2R
		for _ = 1, cnt do
			local ai = a + rr(-5, 5) / R * 1.6
			local ri = r0 + rr(-3, 3.5)
			local sx, sy, sz = rr(2, 4.5), rr(1.3, 2.6), rr(1.8, 3.6)
			local yaw, rx, rz = rr(0, 3.14), rr(-0.18, 0.18), rr(-0.18, 0.18)
			box(CFrame.new(polar(ai, ri, sy / 2 - 0.45)) * CFrame.Angles(0, yaw, 0) * CFrame.Angles(rx, 0, 0) * CFrame.Angles(0, 0, rz), sx, sy, sz, S(chance() < 0.3 and "stoneWarm" or "rubble", 0.08))
		end
		box(CFrame.new(polar(a + 2 / R, r0 + 1, 0.5)) * CFrame.Angles(0, -a + 0.5, 0) * CFrame.Angles(0, 0, 0.16), 6.2, 1.4, 5.2, S("coping"))
	end
	rubble(250, R - 6, 7)
	rubble(300, R - 5.5, 5)
	rubble(140, R - 6, 6)

	---------------- Корни, спускающиеся через стену
	use("Roots")
	-- Цепочка цилиндров по точкам ps, радиус плавно от r0 к r1
	local function tube(ps, r0, r1)
		local n = #ps
		for i = 1, n - 1 do
			local ra = r0 + (r1 - r0) * (i - 1) / (n - 1)
			local rb = r0 + (r1 - r0) * i / (n - 1)
			seg(ps[i], ps[i + 1], ra, rb, S(i % 2 == 0 and "root" or "root2", 0.05), ra * 0.5, true)
		end
	end
	-- Один корень у угла ad (градусы): из леса, через верх стены, вниз по внутренней стороне + 2 ветки
	local function root(ad, rad)
		reseed("Root", ad)
		local a = ad * D2R
		local top = wallTopAt(a)
		local pts = { polar(a + 0.02, R + 14, Ht + 0.1), polar(a + 0.01, R + 9, Ht + 0.4), polar(a, R + T + 0.6, Ht + 1.4) }
		local y = Ht + 4
		while y < top - 1 do
			table.insert(pts, polar(a + rr(-0.6, 0.6) / R, R + T + 0.6, y))
			y += 3
		end
		table.insert(pts, polar(a, R + T - 0.5, top + 0.6))
		table.insert(pts, polar(a, R + 1.2, top + 0.6))
		table.insert(pts, polar(a, R - 0.9, top - 0.6))
		local down = {}
		y = top - 3
		while y > 1.2 do
			a += rr(-1.3, 1.3) / R
			table.insert(pts, polar(a, y < 2.8 and R - 1.25 or R - 0.55, y))
			table.insert(down, { a, y })
			y -= 2.8
		end
		table.insert(pts, polar(a, R - 2.6, 0.3))
		table.insert(pts, polar(a + rr(-1, 1) / R, R - 5, 0.15))
		tube(pts, rad, rad * 0.3)
		for b = 0, 1 do
			local k = math.floor(#down * rr(0.15, 0.55)) + 1
			local d = down[k]
			if d then
				local ba, by = d[1], d[2]
				local bp = { polar(ba, R - 0.55, by) }
				local sgn = b == 1 and 1 or -1
				local yy = by - 2.5
				while yy > 0.8 do
					ba += sgn * rr(0.8, 2) / R
					table.insert(bp, polar(ba, yy < 2.8 and R - 1.2 or R - 0.5, yy))
					yy -= 2.5
				end
				table.insert(bp, polar(ba, R - 2.5, 0.2))
				tube(bp, rad * 0.55, rad * 0.2)
			end
		end
		return a
	end
	local rootA = {}
	for _, d in { 235, 272, 160, 110 } do
		reseed("RootSize", d)
		table.insert(rootA, root(d, rr(0.75, 0.95) * 1.3))
	end

	---------------- Папоротники и мох (у сырых краёв, трещин, корней)
	use("Plants")
	local grassSpots = {} -- кочки травы террейном во дворе: { центр, радиус }
	-- Добавляет кочку сочной травы в точке (x, z) радиусом rad (рисует Builder.paintTerrain)
	local function grassTuft(x, z, rad)
		table.insert(grassSpots, { Vector3.new(x, -2.3, z), rad })
	end
	-- Куст папоротника в точке (x, z), s — масштаб (крупнее, чем в HTML: для Roblox)
	local fernNo = 0
	local function fern(x, z, s)
		s *= 1.6
		fernNo += 1
		local y0 = 0.1 + (fernNo % 5) * 0.09 -- соседние кусты на разной высоте: листья не совпадают
		local n = 7 + math.floor(chance() * 3)
		local base = rr(0, 6.28)
		local st = S(chance() < 0.5 and "fern" or "fern2", 0.1) -- один цвет на куст
		for i = 0, n - 1 do
			local yaw = base + i / n * TAU + rr(-0.2, 0.2)
			local Lf = rr(2.1, 3.2) * s
			local pitch = rr(0.45, 0.85)
			local m1 = CFrame.new(x, y0 + i * 0.05, z) * CFrame.Angles(0, yaw, 0) * CFrame.Angles(0, 0, pitch)
			box(m1 * CFrame.new(Lf * 0.28, 0, 0), Lf * 0.56, 0.18 + i * 0.015, 0.75 * s, st, true)
			local m2 = m1 * CFrame.new(Lf * 0.54, 0, 0) * CFrame.Angles(0, 0, -pitch * 1.15)
			box(m2 * CFrame.new(Lf * 0.24, 0.02 + i * 0.05, 0), Lf * 0.5, 0.15 + i * 0.015, 0.6 * s, st, true)
		end
	end
	-- Пятно мха из 4 плоских кусков (верхи на разной высоте)
	local function mossPatch(x, z, s)
		for i = 0, 3 do
			local ox, oz, yaw = rr(-1.5, 1.5) * s, rr(-1.5, 1.5) * s, rr(0, 3)
			box(CFrame.new(x + ox, 0.2 + i * 0.06, z + oz) * CFrame.Angles(0, yaw, 0), rr(2, 3.6) * s, 0.5, rr(1.6, 3) * s, S(i % 2 == 1 and "moss" or "mossLight", 0.08), true)
		end
	end
	-- Группа папоротников у угла ad (градусы) на радиусе r, пропуская тропы
	local function fernGroup(ad, r, cnt, key)
		reseed("Fern", key or math.floor(ad * 100 + 0.5), cnt)
		for _ = 1, cnt do
			local a = ad * D2R + rr(-3, 3) / r
			local r2 = r + rr(-1.2, 1.2)
			local p = polar(a, r2, 0)
			local sc = rr(0.9, 1.25)
			if not onPath(r2, a) then
				fern(p.X, p.Z, sc)
			end
		end
		local p = polar(ad * D2R, r, 0)
		if not onPath(r, ad * D2R) then
			mossPatch(p.X, p.Z, 1)
			grassTuft(p.X, p.Z, 4)
		end
	end
	for i, a in rootA do
		fernGroup(a / D2R, R - 3.2, 3, "root" .. i) -- ключ по номеру корня: угол его конца меняется с высотой
	end
	fernGroup(258, R - 11, 2)
	fernGroup(150, R - 3, 3)
	fernGroup(305, R - 3.4, 2)
	fernGroup(175, R - 3, 2)
	fernGroup(10, R - 3, 2)
	fernGroup(40, rWO + 2.6, 3)
	fernGroup(298, rWO + 2.6, 2)
	fernGroup(232, rWO + 2.6, 2)
	-- ещё кочки травы вдоль подножия стены (не на тропах)
	for i = 1, math.floor(R / 3) do
		reseed("Tuft", i)
		local a = i / math.floor(R / 3) * TAU + rr(-0.05, 0.05)
		local r = R - rr(2.2, 4.5)
		if not onPath(r, a) then
			local p = polar(a, r, 0)
			grassTuft(p.X, p.Z, rr(3.4, 4.6))
		end
	end

	---------------- Деревья в лесу за стеной (силуэты)
	use("Trees")
	do
		local spotA = 240 * D2R
		local sight = math.atan2(1.95, 1.55)
		local placed, guard = 0, 0
		-- стиль листвы: пышная фактура LeafyGrass, цвет от тёмного к светлому (t = 0..1)
		local function leaf(t)
			local st = mix(S("canopy", 0.08), "canopy2", math.clamp(t, 0, 1))
			st.m = Mat.LeafyGrass
			return st
		end
		-- Лиственное дерево: сужающийся ствол, 2–3 ветки, крона из крупного шара и 6 шаров вокруг
		local function broadleaf(p, h)
			local c = p + Vector3.new(0, h * 0.68, 0) -- центр кроны
			seg(p, c, rr(1.3, 1.7), 0.8, S("trunk"))
			local nb = 2 + math.floor(chance() * 2)
			local ba = rr(0, TAU)
			for b = 1, nb do
				local aa = ba + b / nb * TAU + rr(-0.4, 0.4)
				local from = p + Vector3.new(0, h * rr(0.42, 0.52), 0)
				local to = c + Vector3.new(math.cos(aa) * h * 0.2, h * rr(-0.02, 0.06), math.sin(aa) * h * 0.2)
				seg(from, to, 0.55, 0.35, S("trunk"), 0.3)
			end
			local d0 = h * rr(0.4, 0.46)
			part(CFrame.new(c), Vector3.new(d0, d0, d0), leaf(0.35), Enum.PartType.Ball)
			local ka = rr(0, TAU)
			for k = 1, 6 do
				local aa = ka + k / 6 * TAU + rr(-0.3, 0.3)
				local up = (k % 2 == 0) and rr(0.05, 0.18) or rr(-0.12, 0.02)
				local o = c + Vector3.new(math.cos(aa) * h * 0.2, h * up, math.sin(aa) * h * 0.2)
				local d = d0 * rr(0.55, 0.75)
				part(CFrame.new(o), Vector3.new(d, d, d), leaf(0.15 + up * 3), Enum.PartType.Ball)
			end
			local dt = d0 * rr(0.55, 0.65)
			part(CFrame.new(c + Vector3.new(rr(-1, 1), d0 * 0.42, rr(-1, 1))), Vector3.new(dt, dt, dt), leaf(0.9), Enum.PartType.Ball) -- светлая макушка
		end
		-- Ель: ствол до верхушки и 7 тонких ярусов с зазорами: силуэт почти конус, светлее к верху
		-- maxRad — наибольший радиус нижнего яруса (у стены ель уже, чтобы не врезаться в неё)
		local function conifer(p, h, maxRad)
			seg(p, p + Vector3.new(0, h * 0.97, 0), rr(1.1, 1.4), 0.5, S("trunk"))
			local base, n = math.min(rr(6.5, 8.5), maxRad - 0.9), 7
			local step = h * 0.68 / n
			local yaw = rr(0, TAU)
			for k = 0, n - 1 do
				local t = k / (n - 1)
				local rad = base * (1 - t * 0.82) + 0.5
				local y = p.Y + h * 0.24 + k * step
				-- ярус чуть смещён и повёрнут: ель не выглядит стопкой одинаковых блинов
				local off = Vector3.new(math.cos(yaw + k * 2.1), 0, math.sin(yaw + k * 2.1)) * rr(0, 0.35)
				cyl(CFrame.new(p.X + off.X, y, p.Z + off.Z), rad, rad, step * 0.78, leaf(0.05 + t * 0.85))
			end
			local tip = base * 0.22 + 0.6
			part(CFrame.new(p.X, p.Y + h * 0.24 + n * step + tip * 0.2, p.Z), Vector3.new(tip * 2, tip * 2, tip * 2), leaf(1), Enum.PartType.Ball) -- макушка
		end
		while placed < 34 and guard < 400 do
			guard += 1
			reseed("Tree", guard) -- у каждого дерева своя случайность
			local a, r = rr(0, TAU), rr(R + 12, R + 95)
			local skip = (math.abs(adiff(a, spotA)) < 0.3 and r < R + 110) or (math.abs(adiff(a, sight)) < 0.55 and r < R + 85)
			for _, gt in gates do
				if math.abs(adiff(a, gt)) < haT * 1.4 and r < R + 27 then
					skip = true
				end
			end
			if not skip then
				local p = polar(a, r, Ht - 0.3)
				local h = rr(26, 46)
				if chance() < 0.55 then
					conifer(p, h, r - (R + T) - 1.5)
				else
					broadleaf(p, h * 0.85)
				end
				placed += 1
			end
		end
	end

	---------------- Фигурки для масштаба (размер R15, 5.25 стада)
	use("Figures")
	-- Блочная фигурка в точке (x, y0, z), повёрнутая на yaw
	local function figure(x, y0, z, yaw)
		local m = CFrame.new(x, y0, z) * CFrame.Angles(0, yaw, 0)
		local leg = { c = PALC.figLeg, m = Mat.SmoothPlastic }
		local body = { c = PALC.fig, m = Mat.SmoothPlastic }
		for _, s in { -1, 1 } do
			box(m * CFrame.new(s * 0.5, 1.0, 0), 0.95, 2, 1, leg, true)
			box(m * CFrame.new(s * 1.5, 3.0, 0), 1, 2, 1, body, true)
		end
		box(m * CFrame.new(0, 3.0, 0), 2, 2, 1, body, true)
		cyl(m * CFrame.new(0, 4.05, 0), 0.6, 0.6, 1.2, { c = PALC.figHead, m = Mat.SmoothPlastic }, true)
	end
	figure(-11, 0, R - 15, 0.5)
	do
		local p = polar(65 * D2R, rWO + 4, 0)
		figure(p.X, 0, p.Z, 2.4)
		p = polar(-2 * D2R, R - 3.6, 13.975)
		figure(p.X, p.Y, p.Z, -1.6)
		p = polar(205 * D2R, R - 6, 0)
		figure(p.X, 0, p.Z, 0.9)
	end

	---------------- Тёплый луч: прожектор + видимый «объём» (Beam) + бирюзовый свет из шахты
	use("Light")
	local sa = 240 * D2R
	local sDist, sH = R * 1.75, 1.9 * (H + 2) + 22
	local spotPos = Vector3.new(sDist * math.cos(sa), sH, sDist * math.sin(sa))
	local spotT = Vector3.new(0, 0.5, 0)
	local sd = (spotT - spotPos).Unit
	local slen = (spotT - spotPos).Magnitude
	do
		local glow = { c = Color3.new(1, 1, 1), m = Mat.SmoothPlastic }
		local src = part(CFrame.lookAt(spotT - sd * 58, spotT), Vector3.new(1, 1, 1), glow, nil, true)
		src.Name = "BeamSource"
		src.Transparency = 1
		src.CanQuery = false
		local sl = Instance.new("SpotLight")
		sl.Name = "WarmSpot"
		sl.Face = Enum.NormalId.Front
		sl.Range = 60
		sl.Angle = math.deg(2 * math.atan((wr + 6) / 58))
		sl.Brightness = 6
		sl.Color = Color3.fromRGB(255, 196, 130)
		sl.Shadows = true
		sl.Parent = src
		-- видимый луч: лента от высоты к колодцу
		local a0 = Instance.new("Attachment")
		local a1 = Instance.new("Attachment")
		-- позиции в локальных координатах детали-источника
		a0.Position = src.CFrame:PointToObjectSpace(spotPos + sd * slen * 0.3)
		a1.Position = src.CFrame:PointToObjectSpace(spotT)
		a0.Parent = src
		a1.Parent = src
		local bm = Instance.new("Beam")
		bm.Name = "WarmBeam"
		bm.Attachment0 = a0
		bm.Attachment1 = a1
		bm.Width0 = (wr + 5) * 2 * 0.3
		bm.Width1 = (wr + 5) * 2 * 0.92
		bm.FaceCamera = true
		bm.LightEmission = 1
		bm.LightInfluence = 0
		bm.Color = ColorSequence.new(Color3.fromRGB(255, 205, 140))
		bm.Transparency = NumberSequence.new({
			NumberSequenceKeypoint.new(0, 1),
			NumberSequenceKeypoint.new(0.25, 0.8),
			NumberSequenceKeypoint.new(0.85, 0.74),
			NumberSequenceKeypoint.new(1, 0.92),
		})
		bm.Segments = 1
		bm.Parent = src
		-- бирюзовое свечение воды в глубине шахты
		local tl = part(CFrame.new(0, -40, 0), Vector3.new(1, 1, 1), glow, nil, true) -- свет не достаёт до верха шахты: глубина темнеет к воде
		tl.Name = "TealGlow"
		tl.Transparency = 1
		tl.CanQuery = false
		local pl = Instance.new("PointLight")
		pl.Range = 30
		pl.Brightness = 1.6
		pl.Color = Color3.fromRGB(40, 220, 195)
		pl.Shadows = false
		pl.Parent = tl
	end

	cur = nil
	local info = {
		parts = count, R = R, H = H, D = Dm, W = W, Ht = Ht,
		ringW = ringOut - ringIn, spawn = Vector3.new(0, 3, R - 14), grass = grassSpots,
	}
	return model, info
end

-- Кочки травы-террейна во дворе у колодца и стен: выключены (смотрелись плохо). true — вернуть
Builder.CourtTufts = false

-- Цвет сочной травы террейна (меняй здесь)
Builder.GrassColor = Color3.fromRGB(92, 182, 56)

-- Рисует траву террейном (с анимированными травинками при Terrain.Decoration = true):
-- кольцо леса поверх деталей земли и кочки во дворе. info — второй результат Builder.build
-- Рисует всю траву сразу (все куски подряд, см. paintTerrainTile ниже)
function Builder.paintTerrain(info, terrain)
	terrain = terrain or workspace.Terrain
	pcall(function()
		terrain:SetMaterialColor(Enum.Material.Grass, Builder.GrassColor)
	end)
	for _, tile in Builder.terrainTiles() do
		Builder.paintTerrainTile(info, terrain, tile) -- новые куски без памяти: пишутся все
	end
end

---------------- Трава кусками (для плавной смены размеров в редакторе)
-- Карта делится на квадратные куски TILE×TILE. Каждый кусок перезаписывается целиком (WriteVoxels)
-- без предварительного стирания, поэтому трава не исчезает. Куски идут кольцами от центра.
local TILE = 32 -- размер куска, стад (кратен 4)
local VOX = 4 -- размер вокселя террейна
local Y0, Y1 = -8, 60 -- по высоте: от кочек во дворе до самой высокой лесной земли
local FOREST_OUT = 168 -- трава тянется на столько стад за стену

-- Волнистый край травы-террейна: насколько стад край отступает наружу при угле a (0..~20).
-- Сумма синусоид: плавные «языки» и заливы. Никогда не заходит внутрь зоны изменения двора
function Builder.edgeWave(a)
	local w = 7 + 5 * math.sin(3 * a + 1.3) + 4 * math.sin(7 * a + 0.4) + 2.5 * math.sin(13 * a + 2.1)
	return math.max(0, w)
end

-- Растушёванный край травы: полоса шириной EDGE_BAND за зоной изменения двора, в ней овальные островки
-- травы: у внутреннего края маленькие и редкие, к наружному — крупнее и гуще; дальше сплошная трава.
-- Островки не зависят от размеров двора (считаются один раз) — при смене диаметра не перерисовываются
local EDGE_BAND = 40 -- ширина полосы островков, стад
local EDGE_BLOBS = 150 -- сколько островков в полосе
local edgeBlobs = nil
local function getEdgeBlobs(cut)
	if edgeBlobs and edgeBlobs.cut == cut then
		return edgeBlobs.items
	end
	local g = Random.new(9120)
	local list = {}
	for _ = 1, EDGE_BLOBS do
		local u = math.sqrt(g:NextNumber()) -- чаще ближе к наружному краю полосы
		local a = g:NextNumber() * TAU
		local r = cut + 2 + u * EDGE_BAND
		local ax = (3.2 + 9 * u) * g:NextNumber(0.75, 1.25) -- полуоси овала: растут наружу
		local az = ax * g:NextNumber(0.45, 0.8)
		-- не заходить в зону изменения двора
		r = math.max(r, cut + ax + 0.5)
		local yaw = g:NextNumber() * math.pi
		table.insert(list, { x = r * math.cos(a), z = r * math.sin(a), ax = ax, az = az, c = math.cos(yaw), s = math.sin(yaw) })
	end
	edgeBlobs = { cut = cut, items = list }
	return list
end

-- Высота лесной земли снаружи при высоте стен H (та же формула, что Ht в build)
function Builder.groundHeight(H)
	return math.max(H - math.max(9, H * 0.26), GATE_H + 1)
end

-- Список кусков, покрывающих карту при любых размерах, по возрастанию расстояния от центра
function Builder.terrainTiles()
	local maxR = Builder.Limits.D.max / 2 + FOREST_OUT + VOX
	local n = math.ceil(maxR / TILE)
	local list = {}
	for ix = -n, n - 1 do
		for iz = -n, n - 1 do
			local x0, z0 = ix * TILE, iz * TILE
			-- ближайшая и дальняя точки куска от центра
			local nx = math.clamp(0, x0, x0 + TILE)
			local nz = math.clamp(0, z0, z0 + TILE)
			local dmin = math.sqrt(nx * nx + nz * nz)
			if dmin <= maxR then
				local fx = math.max(math.abs(x0), math.abs(x0 + TILE))
				local fz = math.max(math.abs(z0), math.abs(z0 + TILE))
				table.insert(list, { x0 = x0, z0 = z0, dmin = dmin, dmax = math.sqrt(fx * fx + fz * fz) })
			end
		end
	end
	table.sort(list, function(a, b)
		return a.dmin < b.dmin
	end)
	return list
end

-- Перезаписывает траву в одном куске tile под текущие размеры info:
-- кольцо лесной травы за стеной (слой Ht-7 .. Ht+1) и кочки во дворе
function Builder.paintTerrainTile(info, terrain, tile)
	-- трава-террейн только вне зоны изменения двора: за стеной самого большого двора.
	-- Ближе к стене — земля из деталей (папка Forest), она двигается вместе со стенами без отставания.
	-- Край травы волнистый (edgeWave), чтобы не было видно ровной линии перехода
	local cut = math.max(info.R, Builder.Limits.D.max / 2) + T + 2.5 -- запас на полвокселя: мягкий край не заходит на стену
	-- внешний край леса не зависит от двора: при смене диаметра дальние куски не переписываются
	local outer = Builder.Limits.D.max / 2 + FOREST_OUT
	local yb, yt = info.Ht - 7, info.Ht + 1 -- слой толще вокселя: верх ровный, без дыр
	local G, AIR = Enum.Material.Grass, Enum.Material.Air
	-- островки растушёванного края, задевающие этот кусок
	local blobs = {}
	if tile.dmax > cut and tile.dmin < cut + EDGE_BAND + 25 then
		for _, b in getEdgeBlobs(cut) do
			local e = b.ax + VOX
			if b.x + e > tile.x0 and b.x - e < tile.x0 + TILE and b.z + e > tile.z0 and b.z - e < tile.z0 + TILE then
				table.insert(blobs, b)
			end
		end
	end
	local solid = cut + EDGE_BAND -- отсюда (плюс волна) трава сплошная
	-- кочки, задевающие этот кусок
	local tufts = {}
	if Builder.CourtTufts and tile.dmin < cut then
		for _, g in info.grass do
			local c, rad = g[1], g[2] + VOX
			if c.X + rad > tile.x0 and c.X - rad < tile.x0 + TILE and c.Z + rad > tile.z0 and c.Z - rad < tile.z0 + TILE then
				table.insert(tufts, g)
			end
		end
	end
	local nxz, ny = TILE / VOX, (Y1 - Y0) / VOX
	local mats, occs = table.create(nxz), table.create(nxz)
	for i = 1, nxz do
		local cx = tile.x0 + (i - 0.5) * VOX
		local mi, oi = table.create(ny), table.create(ny)
		for j = 1, ny do
			local cy = Y0 + (j - 0.5) * VOX
			local mj, oj = table.create(nxz), table.create(nxz)
			local vy = math.clamp(math.min(yt, cy + VOX / 2) - math.max(yb, cy - VOX / 2), 0, VOX) / VOX
			for k = 1, nxz do
				local cz = tile.z0 + (k - 0.5) * VOX
				local r = math.sqrt(cx * cx + cz * cz)
				local occ = 0
				if vy > 0 and r > cut - VOX and r < outer + VOX then
					local ce = solid + Builder.edgeWave(math.atan2(cz, cx))
					local h = math.clamp((r - ce) / VOX + 0.5, 0, 1)
					for _, b in blobs do
						local dx, dz = cx - b.x, cz - b.z
						local lx, lz = dx * b.c + dz * b.s, -dx * b.s + dz * b.c
						local d = math.sqrt((lx / b.ax) ^ 2 + (lz / b.az) ^ 2)
						h = math.max(h, math.clamp((1 - d) * b.az / VOX + 0.5, 0, 1))
					end
					h = math.min(h, math.clamp((r - cut) / VOX + 0.5, 0, 1)) -- никогда не внутри зоны двора
					h *= math.clamp((outer - r) / VOX + 0.5, 0, 1)
					occ = h * vy
				end
				for _, g in tufts do
					local d = (Vector3.new(cx, cy, cz) - g[1]).Magnitude
					occ = math.max(occ, math.clamp((g[2] - d) / VOX + 0.5, 0, 1))
				end
				if occ < 0.02 then
					mj[k], oj[k] = AIR, 0
				else
					mj[k], oj[k] = G, occ
				end
			end
			mi[j], oi[j] = mj, oj
		end
		mats[i], occs[i] = mi, oi
	end
	-- кусок не изменился — не пишем: каждая запись заставляет Roblox перестроить сетку террейна,
	-- и при перегрузке на экране остаётся старая трава (нависает над двором)
	local prev = tile.prev
	if prev then
		local same = true
		for i = 1, nxz do
			for j = 1, ny do
				local a, b = occs[i][j], prev[i][j]
				for k = 1, nxz do
					if math.abs(a[k] - b[k]) > 0.01 then
						same = false
						break
					end
				end
				if not same then
					break
				end
			end
			if not same then
				break
			end
		end
		if same then
			return false
		end
	end
	local reg = Region3.new(Vector3.new(tile.x0, Y0, tile.z0), Vector3.new(tile.x0 + TILE, Y1, tile.z0 + TILE))
	terrain:WriteVoxels(reg, VOX, mats, occs)
	tile.prev = occs
	return true
end

return Builder
