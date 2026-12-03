--[[
	SanctuaryEditor — игровой редактор святилища (клиент).
	Ползунки перестраивают карту на лету (сборка ~30 мс), кнопки переводят камеру по видам.
	Карта строится локально у игрока: серверная копия из Workspace заменяется локальной.

	Клавиши: 1 обзор · 2 от глаз · 3 баннер 4:1 · T сверху · P игрок
	           F фигурки · B луч · H спрятать панель (для чистого кадра)
	В видах камеры: ПКМ — вращать, СКМ — сдвиг, колесо — зум.
]]

local Players = game:GetService("Players")
local ReplicatedStorage = game:GetService("ReplicatedStorage")
local UserInputService = game:GetService("UserInputService")
local RunService = game:GetService("RunService")

local Builder = require(ReplicatedStorage:WaitForChild("SanctuaryBuilder"))
local assets = ReplicatedStorage:WaitForChild("SanctuaryAssets")
local player = Players.LocalPlayer
local camera = workspace.CurrentCamera

-- Настройки внешнего вида панели
local UI = {
	bg = Color3.fromRGB(16, 20, 22), line = Color3.fromRGB(60, 70, 72), text = Color3.fromRGB(223, 229, 226),
	dim = Color3.fromRGB(154, 166, 162), btn = Color3.fromRGB(36, 43, 46), btnOn = Color3.fromRGB(59, 74, 67),
	accent = Color3.fromRGB(143, 179, 154), font = Enum.Font.Gotham, fontB = Enum.Font.GothamBold,
}
local SLIDERS = {
	{ key = "H", label = "Wall height" },
	{ key = "D", label = "Courtyard diameter" },
	{ key = "W", label = "Well diameter" },
}
local VIEWS = {
	{ id = "overview", key = "1", label = "Overview" },
	{ id = "eye", key = "2", label = "Eye level" },
	{ id = "banner", key = "3", label = "Banner 4:1" },
	{ id = "top", key = "T", label = "Top-down" },
	{ id = "player", key = "P", label = "Player cam" },
}

local P = table.clone(Builder.Defaults) -- текущие параметры карты
local state = { fig = true, beam = true, rain = true }
local current, info = nil, nil
local dirty, lastBuild, buildMs = true, 0, 0
local refreshUI -- объявлена ниже
local rainResize -- объявлена в разделе «Дождь»
local togglePreview -- объявлена в разделе «Превью»
local terrainDirty, lastPaint = true, 0 -- трава-террейн перерисовывается реже, чем детали
-- Трава-террейн при смене размеров перерисовывается волной: кусками по кольцам от центра наружу.
-- Кусок перезаписывается сразу новыми данными (без стирания), поэтому трава не исчезает и не мигает
local TILES_PER_FRAME = 24 -- сколько кусков травы перерисовывать за кадр (больше — быстрее волна, тяжелее кадр)
local terrainTiles = Builder.terrainTiles() -- куски по возрастанию расстояния от центра
local sweepAt = 0 -- какой кусок волна перерисует следующим (0 — волна стоит)
local painted = false -- трава уже нарисована хотя бы один раз
-- Размеры для травы: высота земли округляется до целого стада вверх, чтобы при смене
-- высоты стен слой переписывался редко (каждая перезапись — тяжёлая перестройка сетки)
--
-- Во время плавной смены размеров (превью) трава сразу рисуется «с запасом» на весь диапазон:
-- вырез — по большему двору, слой — по низкой земле. Roblox перерисовывает террейн с задержкой,
-- и если трава идёт за стенами на ходу, она нависает над двором. Так она меняется дважды:
-- в начале и в конце, а в зазоре между стеной и травой видна зелёная земля из деталей
local paramRange = {} -- key -> функция время -> значение для идущих плавных смен (заполняет tweenParam)
local TERRAIN_LEAD = 0.8 -- на сколько секунд вперёд трава опережает стены (меньше — уже зазор, но возможен навес)
local TERRAIN_STEP = 2 -- вырез округляется до стольких стад (реже перезапись — Roblox успевает перерисовать)
local frozenGrass = nil -- кочки во дворе на момент начала смены (чтобы не переписывать их каждый кадр)
local function terrainInfo(inf)
	local t = table.clone(inf)
	local H = inf.H
	if next(paramRange) then
		-- трава рисуется с учётом того, каким будет размер через TERRAIN_LEAD секунд:
		-- вырез — по большему из «сейчас» и «скоро», слой — по низкой земле
		local soon = os.clock() + TERRAIN_LEAD
		if paramRange.D then
			t.R = math.max(inf.R, paramRange.D(soon) / 2)
		end
		if paramRange.H then
			H = math.min(inf.H, paramRange.H(soon))
		end
		t.grass = frozenGrass or inf.grass
		t.R = math.ceil(t.R / TERRAIN_STEP) * TERRAIN_STEP
	else
		frozenGrass = inf.grass
	end
	t.Ht = math.ceil(math.min(inf.Ht, Builder.groundHeight(H)))
	return t
end

---------------------------------------------------------------- Сборка карты

-- Ограничение из HTML: колодец не должен съедать кольцевую тропу маленького двора
local function constrain()
	local maxW = math.floor(2 * (P.D / 2 - 28.4))
	if P.W > maxW then
		P.W = maxW
	end
end

-- Переносит персонажа в безопасное место, если после пересборки он оказался в стене или над шахтой
local function keepCharacterSafe()
	local ch = player.Character
	local hrp = ch and ch:FindFirstChild("HumanoidRootPart")
	if not hrp or not info then
		return
	end
	local p = hrp.Position
	local flat = Vector3.new(p.X, 0, p.Z)
	local r = flat.Magnitude
	local rWO = info.W / 2 + 2.4
	if p.Y < info.Ht and p.Y > -4 and r > info.R - 2.5 then
		ch:PivotTo(CFrame.new(info.spawn))
	elseif p.Y > -4 and p.Y < 6 and r < rWO + 0.5 then
		local dir = r > 0.1 and flat.Unit or Vector3.zAxis
		ch:PivotTo(CFrame.new(dir * (rWO + 4) + Vector3.new(0, 3, 0)))
	end
end

-- Применяет переключатели (фигурки, луч) к текущей модели
local function applyToggles(model)
	local figs = model:FindFirstChild("Figures")
	if figs then
		for _, p in figs:GetChildren() do
			p.Transparency = state.fig and 0 or 1
		end
	end
	local src = model:FindFirstChild("Light") and model.Light:FindFirstChild("BeamSource")
	if src then
		src.WarmSpot.Enabled = state.beam
		src.WarmBeam.Enabled = state.beam
	end
end

-- Пересобирает карту по текущим P: новая ставится до удаления старой (игрок не проваливается)
local function rebuild()
	local t0 = os.clock()
	local model, inf = Builder.build(P, assets)
	model.Name = "WellSanctuary_Local"
	applyToggles(model)
	model.Parent = workspace
	if current then
		current:Destroy()
	end
	current, info = model, inf
	-- трава: первая сборка — сразу; дальше — убрать при смене высоты/диаметра и нарисовать после остановки
	if not painted then
		workspace.Terrain:Clear()
		pcall(function()
			workspace.Terrain:SetMaterialColor(Enum.Material.Grass, Builder.GrassColor)
		end)
		local ti = terrainInfo(inf)
		for _, tile in terrainTiles do
			tile.prev = nil
			Builder.paintTerrainTile(ti, workspace.Terrain, tile)
		end
		painted = true
		terrainDirty = false
	else
		terrainDirty = true -- волна перерисует траву под новые размеры
	end
	if rainResize then
		rainResize()
	end
	buildMs = (os.clock() - t0) * 1000
	lastBuild = os.clock()
	dirty = false
	keepCharacterSafe()
	if refreshUI then
		refreshUI()
	end
end

-- Локально убираем серверную копию (она нужна для редактора Studio и спавна)
local function removeServerCopy()
	for _, c in workspace:GetChildren() do
		if c.Name == "WellSanctuary" then
			c:Destroy()
		end
	end
end

---------------------------------------------------------------- Камера

---------------------------------------------------------------- Гроза: облака, дождь из облаков, молнии

local Lighting = game:GetService("Lighting")
local SoundService = game:GetService("SoundService")
local TS = game:GetService("TweenService")

-- Настройки грозы (меняй здесь)
local WX = {
	density = 1, -- сила дождя: 0.5 морось, 1 дождь, 2 ливень
	cloudLift = 78, -- высота низа облаков над верхом стен
	cloudSpread = 40, -- насколько облачный слой выходит за стену
	drift = 0.012, -- скорость вращения облачного слоя, рад/с
	dropSpeed = 130, -- скорость капель, стад/с
	strikeEvery = { 6, 12 }, -- пауза между молниями, с
	thunderId = "rbxassetid://139319051979882",
	rainId = "rbxassetid://5911952995",
	tex = { drop = "rbxassetid://4509687978", splash = "rbxassetid://241576804", ripple = "rbxassetid://838367768" },
	cloudTop = Color3.fromRGB(186, 194, 205), cloudMid = Color3.fromRGB(122, 132, 148), cloudBase = Color3.fromRGB(72, 80, 94),
	fogColor = Color3.fromRGB(205, 215, 222), fogAlpha = 0.15, -- туман в лесу: цвет и плотность одного клуба
	bolt = Color3.fromRGB(225, 236, 255),
}

local stormFolder = Instance.new("Folder")
stormFolder.Name = "StormFX"
stormFolder.Parent = workspace
local rainEmitters = {} -- все эмиттеры дождя (для переключателя)
local clouds = {} -- { model, emit, nx, nz, w }
local cloudScale = 1
local wxRng = Random.new(777)

-- Невидимая деталь без коллизии (источник частиц или света)
local function fxPart(name, size, parent)
	local p = Instance.new("Part")
	p.Name = name
	p.Anchored = true
	p.CanCollide = false
	p.CanQuery = false
	p.CanTouch = false
	p.CastShadow = false
	p.Transparency = 1
	p.Size = size
	p.Parent = parent or stormFolder
	return p
end

-- Создаёт эмиттер частиц со свойствами props и запоминает его для переключателя
local function emitter(parent, props)
	local e = Instance.new("ParticleEmitter")
	for k, v in props do
		e[k] = v
	end
	e.Parent = parent
	table.insert(rainEmitters, e)
	return e
end

-- Объёмный дым: эмиттер мягких клубов внутри детали-коробки (частицы привязаны к детали и плывут вместе с ней)
-- props: color, size {мин, макс}, rate, life {мин, макс}, alpha (непрозрачность в середине жизни 0..1)
local SMOKE_TEX = "rbxasset://textures/particles/smoke_main.dds"
local function smoke(parent, props)
	local a = 1 - props.alpha
	local e = emitter(parent, {
		Texture = SMOKE_TEX, Shape = Enum.ParticleEmitterShape.Box, ShapeStyle = Enum.ParticleEmitterShapeStyle.Volume,
		Rate = props.rate, Lifetime = NumberRange.new(props.life[1], props.life[2]),
		Speed = NumberRange.new(0.2, 0.8), SpreadAngle = Vector2.new(180, 180),
		Rotation = NumberRange.new(0, 360), RotSpeed = NumberRange.new(-5, 5),
		Size = NumberSequence.new({ NumberSequenceKeypoint.new(0, props.size[1]), NumberSequenceKeypoint.new(1, props.size[2]) }),
		Transparency = NumberSequence.new({ NumberSequenceKeypoint.new(0, 1), NumberSequenceKeypoint.new(0.25, a), NumberSequenceKeypoint.new(0.75, a), NumberSequenceKeypoint.new(1, 1) }),
		Color = ColorSequence.new(props.color), LightEmission = 0, LightInfluence = props.light or 0.5,
		LockedToPart = props.locked ~= false, Acceleration = props.accel or Vector3.zero,
	})
	e:SetAttribute("Prefill", math.floor(props.rate * (props.life[1] + props.life[2]) / 2 * 0.7))
	return e
end

-- Объёмное облако из частиц дыма, вытянутое и повёрнутое случайно:
-- тёмное плотное брюхо внизу и светлые клубы сверху. Строится вокруг начала координат, w — ширина облака
local function makeCloud(w)
	local m = Instance.new("Model")
	m.Name = "Cloud"
	local rot = CFrame.Angles(0, wxRng:NextNumber(0, math.pi * 2), 0)
	local belly = fxPart("CloudBelly", Vector3.new(w * 1.35, w * 0.12, w * 0.7), m)
	belly.CFrame = CFrame.new(0, w * 0.08, 0) * rot
	smoke(belly, { color = WX.cloudBase, size = { w * 0.42, w * 0.58 }, rate = 10, life = { 10, 14 }, alpha = 0.68 })
	local body = fxPart("CloudBody", Vector3.new(w * 1.1, w * 0.22, w * 0.55), m)
	body.CFrame = CFrame.new(0, w * 0.24, 0) * rot
	smoke(body, { color = WX.cloudMid, size = { w * 0.38, w * 0.52 }, rate = 9, life = { 10, 14 }, alpha = 0.55 })
	local top = fxPart("CloudTop", Vector3.new(w * 0.7, w * 0.16, w * 0.4), m)
	top.CFrame = CFrame.new(0, w * 0.4, 0) * rot
	smoke(top, { color = WX.cloudTop, size = { w * 0.32, w * 0.44 }, rate = 6, life = { 9, 12 }, alpha = 0.45, light = 0.7 })
	m.WorldPivot = CFrame.new()
	m.Parent = stormFolder
	return m
end

-- Капли под облаком: площадка у его низа, штрихи летят до земли
local function makeRain(w)
	local p = fxPart("RainFromCloud", Vector3.new(w * 0.75, 1, w * 0.75))
	for i = 1, 2 do
		emitter(p, {
			Name = "Drops" .. i, Texture = WX.tex.drop, EmissionDirection = Enum.NormalId.Bottom,
			Speed = NumberRange.new(WX.dropSpeed - 8, WX.dropSpeed + 8), Lifetime = NumberRange.new(1),
			Size = NumberSequence.new(0.42), Squash = NumberSequence.new(3), Transparency = NumberSequence.new(0.45),
			Orientation = Enum.ParticleOrientation.FacingCameraWorldUp, LightEmission = 0.35, LightInfluence = 0.6,
			Color = ColorSequence.new(Color3.fromRGB(205, 220, 240)),
		})
	end
	return p
end

-- Облачный слой: облако в центре + два кольца (позиции в долях радиуса слоя)
do
	local spots = { { 0, 0 } }
	for i = 1, 6 do
		local a = i / 6 * math.pi * 2 + wxRng:NextNumber(-0.2, 0.2)
		table.insert(spots, { math.cos(a) * 0.46, math.sin(a) * 0.46 })
	end
	for i = 1, 10 do
		local a = (i + 0.5) / 10 * math.pi * 2 + wxRng:NextNumber(-0.15, 0.15)
		table.insert(spots, { math.cos(a) * 0.86, math.sin(a) * 0.86 })
	end
	for _, sp in spots do
		local w = wxRng:NextNumber(32, 42)
		table.insert(clouds, { model = makeCloud(w), emit = makeRain(w), nx = sp[1], nz = sp[2], w = w })
	end
end

-- Брызги и круги на полу двора: 4 полосы вокруг колодца (над шахтой не висят)
local pads = {}
for i = 1, 4 do
	local p = fxPart("RainSplash" .. i, Vector3.new(10, 0.2, 10))
	local splash = emitter(p, {
		Name = "Splash", Texture = WX.tex.splash, EmissionDirection = Enum.NormalId.Top, Speed = NumberRange.new(0),
		Lifetime = NumberRange.new(0.25, 0.4), Acceleration = Vector3.new(0, -5, 0), Rotation = NumberRange.new(-360, 360),
		Size = NumberSequence.new({ NumberSequenceKeypoint.new(0, 0.2), NumberSequenceKeypoint.new(1, 1.2) }),
		Transparency = NumberSequence.new({ NumberSequenceKeypoint.new(0, 0.6), NumberSequenceKeypoint.new(0.15, 0.3), NumberSequenceKeypoint.new(0.6, 0.7), NumberSequenceKeypoint.new(1, 1) }),
		LightEmission = 0.4, LightInfluence = 0.6,
	})
	local ripple = emitter(p, {
		Name = "Ripple", Texture = WX.tex.ripple, EmissionDirection = Enum.NormalId.Top, Speed = NumberRange.new(0.01),
		Lifetime = NumberRange.new(0.35, 0.6), Rotation = NumberRange.new(-360, 360), Orientation = Enum.ParticleOrientation.VelocityPerpendicular,
		Size = NumberSequence.new({ NumberSequenceKeypoint.new(0, 0), NumberSequenceKeypoint.new(0.5, 0.8), NumberSequenceKeypoint.new(1, 1.2) }),
		Transparency = NumberSequence.new({ NumberSequenceKeypoint.new(0, 1), NumberSequenceKeypoint.new(0.5, 0.35), NumberSequenceKeypoint.new(1, 1) }),
		LightInfluence = 1,
	})
	pads[i] = { part = p, splash = splash, ripple = ripple }
end

-- Туман в лесу вокруг святилища: кольцо низких облаков дымки над травой (во время грозы)
local FOG_COUNT = 16
local fogParts = {}
for i = 1, FOG_COUNT do
	local p = fxPart("ForestFog" .. i, Vector3.new(44, 6, 44))
	smoke(p, { color = WX.fogColor, size = { 18, 28 }, rate = 1.8, life = { 12, 16 }, alpha = WX.fogAlpha, light = 0.6,
		locked = false, accel = Vector3.new(0.25, 0, 0.1) })
	fogParts[i] = { part = p, a = (i - 1) / FOG_COUNT * math.pi * 2 + wxRng:NextNumber(-0.15, 0.15), k = wxRng:NextNumber(0.15, 0.85) }
end

-- Звуки: шум дождя по кругу + гром (если аудио доступно в этом плейсе)
local rainSound = Instance.new("Sound")
rainSound.SoundId = WX.rainId
rainSound.Looped = true
rainSound.Volume = 0.35
rainSound.Parent = SoundService
local thunderSound = Instance.new("Sound")
thunderSound.SoundId = WX.thunderId
thunderSound.Volume = 0.9
thunderSound.Parent = SoundService

-- Подгоняет облачный слой и брызги под размер двора (вызывается после каждой пересборки)
rainResize = function()
	if not info then
		return
	end
	local R = info.R
	-- облака: масштаб слоя по радиусу двора, плотность дождя по площади под облаком
	local sc = math.clamp((R + WX.cloudSpread) / 100, 0.8, 1.7)
	if math.abs(sc - cloudScale) > 0.03 then
		for _, c in clouds do
			c.model:ScaleTo(sc)
			c.emit.Size = Vector3.new(c.w * 0.75 * sc, 1, c.w * 0.75 * sc)
		end
		cloudScale = sc
	end
	for _, c in clouds do
		local area = c.emit.Size.X * c.emit.Size.Z
		for _, e in c.emit:GetChildren() do
			e.Rate = math.min(area * 0.5, 900) * WX.density
			e.Lifetime = NumberRange.new((info.H + WX.cloudLift) / WX.dropSpeed)
		end
	end
	-- брызги: 4 полосы вокруг колодца
	local h = info.W / 2 + 2.4 + 1.5
	local y = 0.45
	local boxes = {
		{ Vector3.new(0, y, (h + R) / 2), Vector3.new(2 * R, 0.2, R - h) },
		{ Vector3.new(0, y, -(h + R) / 2), Vector3.new(2 * R, 0.2, R - h) },
		{ Vector3.new((h + R) / 2, y, 0), Vector3.new(R - h, 0.2, 2 * h) },
		{ Vector3.new(-(h + R) / 2, y, 0), Vector3.new(R - h, 0.2, 2 * h) },
	}
	for i, b in boxes do
		local pad = pads[i]
		pad.part.CFrame = CFrame.new(b[1])
		pad.part.Size = b[2]
		local area = b[2].X * b[2].Z
		pad.splash.Rate = area * 0.08 * WX.density
		pad.ripple.Rate = area * 0.05 * WX.density
	end
	-- туман: кольцо от стены до опушки, низко над травой леса
	for _, f in fogParts do
		local r = R + 12 + f.k * 55
		f.part.CFrame = CFrame.new(math.cos(f.a) * r, info.Ht + 2, math.sin(f.a) * r)
	end
end

-- Облака медленно плывут по кругу, дождь идёт под ними
RunService.Heartbeat:Connect(function()
	if not info or not state.rain then
		return
	end
	local ang = os.clock() * WX.drift
	local Rc = info.R + WX.cloudSpread
	local baseY = info.H + WX.cloudLift
	local ca, sa = math.cos(ang), math.sin(ang)
	for _, c in clouds do
		local x = (c.nx * ca - c.nz * sa) * Rc
		local z = (c.nx * sa + c.nz * ca) * Rc
		c.model:PivotTo(CFrame.new(x, baseY, z))
		c.emit.CFrame = CFrame.new(x, baseY - 0.6, z)
	end
end)

-- Настроение света: при грозе чуть темнее и туманнее, без неё — исходные значения
local atmo = Lighting:FindFirstChildOfClass("Atmosphere")
local baseMood = { exp = Lighting.ExposureCompensation, dens = atmo and atmo.Density, haze = atmo and atmo.Haze }
local flash = Instance.new("ColorCorrectionEffect")
flash.Name = "LightningFlash"
flash.Parent = Lighting
-- Плавно переключает освещение под грозу
local function stormMood(on)
	local ti = TweenInfo.new(1.5, Enum.EasingStyle.Sine)
	TS:Create(Lighting, ti, { ExposureCompensation = on and baseMood.exp - 0.25 or baseMood.exp }):Play()
	if atmo then
		TS:Create(atmo, ti, { Density = on and baseMood.dens + 0.08 or baseMood.dens, Haze = on and baseMood.haze + 0.8 or baseMood.haze }):Play()
	end
end

-- Отрезок молнии: светящийся брусок от a до b
local function boltSegment(a, b, thick, parent)
	local p = Instance.new("Part")
	p.Anchored = true
	p.CanCollide = false
	p.CanQuery = false
	p.CanTouch = false
	p.CastShadow = false
	p.Material = Enum.Material.Neon
	p.Color = WX.bolt
	p.Size = Vector3.new(thick, thick, (b - a).Magnitude + thick * 0.5)
	p.CFrame = CFrame.lookAt((a + b) / 2, b)
	p.Parent = parent
	return p
end

-- Ломаная линия молнии от top до bottom с боковыми отклонениями
local function boltPath(top, bottom, n, wiggle)
	local pts = { top }
	for i = 1, n - 1 do
		local t = i / n
		local p = top:Lerp(bottom, t)
		local j = wiggle * (1 - t * 0.6)
		table.insert(pts, p + Vector3.new(wxRng:NextNumber(-j, j), wxRng:NextNumber(-1, 1), wxRng:NextNumber(-j, j)))
	end
	table.insert(pts, bottom)
	return pts
end

-- Удар молнии: из случайного облака в лес за стеной (иногда во двор), вспышка неба и гром
local function strike()
	if not state.rain or not info then
		return
	end
	local c = clouds[wxRng:NextInteger(1, #clouds)]
	local top = c.model:GetPivot().Position + Vector3.new(0, 1, 0)
	local tx, tz = top.X + wxRng:NextNumber(-20, 20), top.Z + wxRng:NextNumber(-20, 20)
	local r = Vector2.new(tx, tz).Magnitude
	local groundY = r > info.R + 5 and info.Ht or 0.2
	local bottom = Vector3.new(tx, groundY, tz)
	local bolt = Instance.new("Model")
	bolt.Name = "Bolt"
	local pts = boltPath(top, bottom, 10, 6)
	for i = 1, #pts - 1 do
		boltSegment(pts[i], pts[i + 1], 0.8, bolt)
	end
	for _ = 1, wxRng:NextInteger(1, 2) do -- ответвления
		local k = wxRng:NextInteger(2, 5)
		local from = pts[k]
		local to = from + Vector3.new(wxRng:NextNumber(-18, 18), -wxRng:NextNumber(18, 30), wxRng:NextNumber(-18, 18))
		local bp = boltPath(from, to, 4, 3)
		for i = 1, #bp - 1 do
			boltSegment(bp[i], bp[i + 1], 0.4, bolt)
		end
	end
	local glow = fxPart("BoltGlow", Vector3.new(1, 1, 1), bolt)
	glow.CFrame = CFrame.new(top:Lerp(bottom, 0.3))
	local pl = Instance.new("PointLight")
	pl.Range = 60
	pl.Brightness = 6
	pl.Color = WX.bolt
	pl.Parent = glow
	bolt.Parent = stormFolder
	-- Показывает или прячет молнию (для мерцания)
	local function show(v)
		for _, p in bolt:GetChildren() do
			if p.Name ~= "BoltGlow" then
				p.Transparency = v and 0 or 1
			end
		end
		pl.Enabled = v
		flash.Brightness = v and 0.3 or 0.08
	end
	task.spawn(function()
		show(true)
		task.wait(0.08)
		show(false)
		task.wait(0.07)
		show(true)
		task.wait(0.25)
		local ti = TweenInfo.new(0.4)
		for _, p in bolt:GetChildren() do
			if p.Name ~= "BoltGlow" then
				TS:Create(p, ti, { Transparency = 1 }):Play()
			end
		end
		TS:Create(flash, ti, { Brightness = 0 }):Play()
		TS:Create(pl, ti, { Brightness = 0 }):Play()
		task.wait(0.45)
		bolt:Destroy()
	end)
	-- гром с задержкой по расстоянию до камеры
	local dist = (camera.CFrame.Position - bottom).Magnitude
	task.delay(math.clamp(dist / 300, 0.3, 2), function()
		local snd = thunderSound:Clone()
		snd.PlaybackSpeed = wxRng:NextNumber(0.85, 1.1)
		snd.Parent = SoundService
		snd:Play()
		snd.Ended:Once(function()
			snd:Destroy()
		end)
	end)
end

-- Включает/выключает грозу: облака, дождь, брызги, звук, свет (кнопка Storm и клавиша N)
-- smooth = true: плавно (облака набираются и тают сами, звук затихает) — для превью
local function setRain(on, smooth)
	state.rain = on
	for _, e in rainEmitters do
		e.Enabled = on
		if not on and not smooth then
			e:Clear()
		end
	end
	if on or not smooth then
		for _, c in clouds do
			c.model.Parent = on and stormFolder or nil
		end
	end
	-- облака и туман сразу густые, не ждём, пока наберутся частицы (в плавном режиме — набираются сами)
	if on and not smooth then
		task.defer(function()
			for _, e in rainEmitters do
				local n = e:GetAttribute("Prefill")
				if n and n > 0 then
					e:Emit(n)
				end
			end
		end)
	end
	if smooth then
		if on then
			rainSound.Volume = 0
			rainSound.Playing = true
		end
		local tw = TS:Create(rainSound, TweenInfo.new(4), { Volume = on and 0.35 or 0 })
		tw:Play()
		if not on then
			tw.Completed:Once(function()
				if not state.rain then
					rainSound.Playing = false
				end
			end)
		end
	else
		rainSound.Volume = 0.35
		rainSound.Playing = on
	end
	stormMood(on)
	if refreshUI then
		refreshUI()
	end
end

-- Молнии сами по себе, пока идёт гроза
task.spawn(function()
	while true do
		task.wait(wxRng:NextNumber(WX.strikeEvery[1], WX.strikeEvery[2]))
		if state.rain then
			strike()
		end
	end
end)
task.defer(function()
	setRain(state.rain)
end)

---------------------------------------------------------------- Камера (орбита)

local cam = { target = Vector3.new(0, 4, 0), yaw = 0.6, pitch = 0.8, dist = 300, fov = 45 }
local preview = { active = false, spin = 0, cur = 0, thread = nil } -- состояние режима превью
local mode = "player"
local anim = nil

-- Позиция камеры по параметрам орбиты
local function eyeOf(c)
	local cp = math.cos(c.pitch)
	return c.target + Vector3.new(cp * math.sin(c.yaw), math.sin(c.pitch), cp * math.cos(c.yaw)) * c.dist
end

-- Параметры орбиты из точки камеры и цели
local function fromEye(eye, target, fov)
	local v = eye - target
	local d = v.Magnitude
	return { target = target, yaw = math.atan2(v.X, v.Z), pitch = math.asin(math.clamp(v.Y / d, -1, 1)), dist = d, fov = fov }
end

-- Виды камеры (те же, что в HTML), считаются от текущих размеров
local function viewDef(name)
	local R, H = P.D / 2, P.H
	if name == "overview" then
		return fromEye(Vector3.new(R * 1.55, R * 1.75 + H * 0.6, R * 1.95), Vector3.new(0, 2, -R * 0.06), 42)
	elseif name == "eye" then
		return fromEye(Vector3.new(-3, 4.6, R - 9), Vector3.new(1.5, 7.2, -R * 0.55), 62)
	elseif name == "banner" then
		return fromEye(Vector3.new(-R * 0.18, H * 0.62, R * 0.93), Vector3.new(R * 0.03, H * 0.16, -R * 0.32), 26)
	elseif name == "top" then
		return { target = Vector3.new(0, 0, 0), yaw = 0, pitch = 1.553, dist = 1100, fov = math.deg(2 * math.atan((R + 14) / 1100)) }
	end
	return nil
end

-- Вертикальный угол обзора на весь экран; в баннере fov задан для полосы 4:1
local function screenFov(fov)
	if mode ~= "banner" then
		return fov
	end
	local vs = camera.ViewportSize
	local stripH = math.min(vs.Y, vs.X / 4)
	return math.deg(2 * math.atan(math.tan(math.rad(fov / 2)) * vs.Y / stripH))
end

local letterbox -- чёрные полосы баннера (создаются в buildUI)
local planHump -- дуга перелёта, объявлена ниже («Камера не уходит под землю»)

-- Переключает вид: плавный перелёт камеры за 0.9 с; "player" возвращает обычную камеру
local function setView(name)
	local prevMode = mode
	mode = name
	if name == "player" then
		anim = nil
		camera.CameraType = Enum.CameraType.Custom
		camera.FieldOfView = 70
	else
		local from
		if prevMode == "player" then
			local cf = camera.CFrame
			from = fromEye(cf.Position, cf.Position + cf.LookVector * 40, camera.FieldOfView)
		else
			from = { target = cam.target, yaw = cam.yaw, pitch = cam.pitch, dist = cam.dist, fov = cam.fov }
		end
		local to = viewDef(name)
		local dy = to.yaw - from.yaw
		while dy > math.pi do
			dy -= 2 * math.pi
		end
		while dy < -math.pi do
			dy += 2 * math.pi
		end
		to.yaw = from.yaw + dy
		for k, v in from do
			cam[k] = v
		end
		anim = planHump({ from = from, to = to, t0 = os.clock(), dur = 0.9 })
	end
	if letterbox then
		letterbox.Visible = name == "banner"
	end
	if refreshUI then
		refreshUI()
	end
end

---------------------------------------------------------------- Камера не уходит под землю
-- Настройки (меняй здесь)
local CAM_SAFE = {
	margin = 4, -- запас над верхом стены, стад
	forest = 8, -- запас над землёй леса (травинки террейна высокие), стад
	court = 2, -- минимальная высота камеры над полом двора
	ramp = 3, -- за сколько стад до стены камера начинает подниматься
	fall = 1.5, -- скорость, с которой камера опускается обратно (1/с)
}
local WALL_T = 5 -- толщина стены (T в SanctuaryBuilder)
local camLift = 0 -- текущий подъём камеры над расчётной точкой

-- Минимально допустимая высота камеры на расстоянии r от центра:
-- во дворе — над полом, над стеной — выше стены, в лесу — выше травы. Между зонами плавные пандусы
local function groundAt(r)
	if not info then
		return -math.huge
	end
	local R, wallY, forestY = info.R, info.H + CAM_SAFE.margin, info.Ht + CAM_SAFE.forest
	local function lerp(a, b, t)
		return a + (b - a) * math.clamp(t, 0, 1)
	end
	if r <= R - CAM_SAFE.ramp then
		return CAM_SAFE.court
	elseif r <= R then
		return lerp(CAM_SAFE.court, wallY, (r - (R - CAM_SAFE.ramp)) / CAM_SAFE.ramp)
	elseif r <= R + WALL_T + 2 then
		return wallY
	end
	return lerp(wallY, forestY, (r - (R + WALL_T + 2)) / 6)
end

-- Сколько не хватает точке до безопасной высоты (0, если всё в порядке)
local function deficitAt(p)
	return math.max(0, groundAt(Vector2.new(p.X, p.Z).Magnitude) - p.Y)
end

-- Параметры орбиты на доле e пути перелёта a
local function animAt(a, e)
	local f, to = a.from, a.to
	return {
		target = f.target:Lerp(to.target, e),
		yaw = f.yaw + (to.yaw - f.yaw) * e,
		pitch = f.pitch + (to.pitch - f.pitch) * e,
		dist = math.exp(math.log(f.dist) + (math.log(to.dist) - math.log(f.dist)) * e),
		fov = f.fov + (to.fov - f.fov) * e,
	}
end

-- Высота «горба» перелёта: путь заранее проверяется по точкам, и если он проходит
-- сквозь стену или землю, камера летит по дуге над ними
-- форма дуги: быстрее набирает высоту у краёв, поэтому горб ниже и без рывков
local function humpShape(e)
	return math.sin(math.pi * math.clamp(e, 0, 1)) ^ 0.5
end

planHump = function(a)
	local hump = 0
	for i = 1, 63 do
		local e = i / 64
		local s = humpShape(e)
		if s > 0.2 then
			hump = math.max(hump, deficitAt(eyeOf(animAt(a, e))) / s)
		end
	end
	a.hump = hump
	a.e = 0
	return a
end

-- Шаг анимации перелёта (плавный старт и остановка, дистанция — по логарифму)
local function stepAnim()
	if not anim then
		return
	end
	local t = math.min(1, (os.clock() - anim.t0) / anim.dur)
	local e = t < 0.5 and 4 * t * t * t or 1 - (-2 * t + 2) ^ 3 / 2
	for k, v in animAt(anim, e) do
		cam[k] = v
	end
	anim.e = e
	if t >= 1 then
		anim = nil
	end
end

-- Безопасная точка камеры: дуга перелёта + подъём над землёй.
-- Поднимается сразу, опускается плавно (без рывков при облёте и смене размеров карты)
local function safeEye(eye, dt)
	if anim and anim.hump and anim.hump > 0 then
		eye += Vector3.new(0, anim.hump * humpShape(anim.e or 0), 0)
	end
	local need = deficitAt(eye)
	if need > camLift then
		camLift = need
	else
		camLift += (need - camLift) * math.min(1, dt * CAM_SAFE.fall)
	end
	return eye + Vector3.new(0, camLift, 0)
end

RunService:BindToRenderStep("SanctuaryCamera", Enum.RenderPriority.Camera.Value + 1, function(dt)
	if mode == "player" then
		return
	end
	stepAnim()
	-- в превью камера медленно облетает цель; скорость вращения меняется плавно, без рывков
	if preview.active then
		local want = anim and 0 or preview.spin
		preview.cur += (want - preview.cur) * math.min(1, dt * 1.2)
		if not anim then
			cam.yaw += preview.cur * dt
		end
	end
	camera.CameraType = Enum.CameraType.Scriptable
	local eye = safeEye(eyeOf(cam), dt)
	local up = cam.pitch > 1.5 and Vector3.new(-math.sin(cam.yaw), 0, -math.cos(cam.yaw)) or Vector3.yAxis
	camera.CFrame = CFrame.lookAt(eye, cam.target, up)
	camera.FieldOfView = math.clamp(screenFov(cam.fov), 1, 120)
end)

-- Панорамирование: сдвиг цели в плоскости экрана на dx, dy пикселей
local function pan(dx, dy)
	local h = camera.ViewportSize.Y
	local cf = camera.CFrame
	local s = 2 * cam.dist * math.tan(math.rad(camera.FieldOfView / 2)) / h
	cam.target += cf.RightVector * (-dx * s) + cf.UpVector * (dy * s)
end

local drag = nil -- "orbit" | "pan"
UserInputService.InputBegan:Connect(function(input, processed)
	if mode ~= "player" and not processed and not preview.active then
		if input.UserInputType == Enum.UserInputType.MouseButton2 then
			drag = "orbit"
		elseif input.UserInputType == Enum.UserInputType.MouseButton3 then
			drag = "pan"
		end
		if drag then
			anim = nil
			UserInputService.MouseBehavior = Enum.MouseBehavior.LockCurrentPosition
		end
	end
end)
UserInputService.InputEnded:Connect(function(input)
	if input.UserInputType == Enum.UserInputType.MouseButton2 or input.UserInputType == Enum.UserInputType.MouseButton3 then
		if drag then
			drag = nil
			UserInputService.MouseBehavior = Enum.MouseBehavior.Default
		end
	end
end)
UserInputService.InputChanged:Connect(function(input, processed)
	if mode == "player" then
		return
	end
	if input.UserInputType == Enum.UserInputType.MouseMovement and drag then
		local d = input.Delta
		if drag == "orbit" then
			cam.yaw -= d.X * 0.005
			cam.pitch = math.clamp(cam.pitch + d.Y * 0.005, -0.35, 1.553)
		else
			pan(d.X, d.Y)
		end
	elseif input.UserInputType == Enum.UserInputType.MouseWheel and not processed and not preview.active then
		anim = nil
		cam.dist = math.clamp(cam.dist * math.exp(-input.Position.Z * 0.12), 1.5, 1500)
	end
end)

---------------------------------------------------------------- Панель (UI)

local TweenService = game:GetService("TweenService")

-- Шрифт интерфейса: Builder Sans (фирменный шрифт Roblox) в четырёх начертаниях
local FONT = "rbxasset://fonts/families/BuilderSans.json"
local F = {
	reg = Font.new(FONT, Enum.FontWeight.Regular),
	med = Font.new(FONT, Enum.FontWeight.Medium),
	bold = Font.new(FONT, Enum.FontWeight.Bold),
	heavy = Font.new(FONT, Enum.FontWeight.ExtraBold),
}
-- Цвета интерфейса (меняй здесь)
local C = {
	panel = Color3.fromRGB(13, 18, 20), card = Color3.fromRGB(26, 34, 37), cardHi = Color3.fromRGB(36, 47, 51),
	on = Color3.fromRGB(34, 62, 48), stroke = Color3.fromRGB(56, 68, 70), accent = Color3.fromRGB(134, 214, 160),
	warm = Color3.fromRGB(242, 184, 114), text = Color3.fromRGB(236, 241, 238), dim = Color3.fromRGB(152, 167, 161),
	faint = Color3.fromRGB(100, 114, 109), track = Color3.fromRGB(40, 50, 54), white = Color3.fromRGB(248, 250, 249),
}
local QUICK = TweenInfo.new(0.16, Enum.EasingStyle.Quad, Enum.EasingDirection.Out)

-- Создаёт элемент интерфейса со свойствами props
local function new(class, props, parent)
	local o = Instance.new(class)
	for k, v in props do
		o[k] = v
	end
	o.Parent = parent
	return o
end

-- Скругление углов
local function corner(o, px)
	return new("UICorner", { CornerRadius = UDim.new(0, px) }, o)
end

-- Обводка по краю элемента
local function stroke(o, color, transparency)
	return new("UIStroke", { Color = color, Transparency = transparency or 0, Thickness = 1, ApplyStrokeMode = Enum.ApplyStrokeMode.Border }, o)
end

-- Внутренние отступы
local function pad(o, t, r, b, l)
	return new("UIPadding", { PaddingTop = UDim.new(0, t), PaddingRight = UDim.new(0, r), PaddingBottom = UDim.new(0, b), PaddingLeft = UDim.new(0, l) }, o)
end

-- Короткая плавная анимация свойств
local function tween(o, props)
	TweenService:Create(o, QUICK, props):Play()
end

-- Текстовая надпись без фона
local function label(parent, text, font, size, color, props)
	local t = new("TextLabel", {
		BackgroundTransparency = 1, Text = text, FontFace = font, TextSize = size, TextColor3 = color,
		TextXAlignment = Enum.TextXAlignment.Left, Size = UDim2.new(1, 0, 0, size + 4),
	}, parent)
	for k, v in props or {} do
		t[k] = v
	end
	return t
end

local viewButtons, toggleButtons, sliderRefs, stats = {}, {}, {}, {}
local panel, body, hint, bannerTag
local previewHidden = {} -- части панели, скрытые в превью: шапка, CAMERA, сводка (остаются DISPLAY и DIMENSIONS)

-- Заголовок секции (CAMERA / DISPLAY / DIMENSIONS)
local function section(parent, title, order)
	return label(parent, title, F.bold, 13, C.faint, { LayoutOrder = order, Size = UDim2.new(1, 0, 0, 16) })
end

-- Карточка-кнопка: значок клавиши + подпись. Возвращает функцию подсветки setOn(bool)
local function keyButton(parent, key, text, order, onClick)
	local b = new("TextButton", { AutoButtonColor = false, Text = "", BackgroundColor3 = C.card, LayoutOrder = order }, parent)
	corner(b, 9)
	local st = stroke(b, C.stroke, 0.35)
	local badge = new("TextLabel", {
		BackgroundColor3 = C.track, AnchorPoint = Vector2.new(0, 0.5), Position = UDim2.new(0, 9, 0.5, 0), Size = UDim2.fromOffset(28, 28),
		Text = key, FontFace = F.bold, TextSize = 15, TextColor3 = C.dim,
	}, b)
	corner(badge, 7)
	label(b, text, F.med, 18, C.text, { Position = UDim2.new(0, 47, 0, 0), Size = UDim2.new(1, -52, 1, 0) })
	local on = false
	b.MouseEnter:Connect(function()
		if not on then
			tween(b, { BackgroundColor3 = C.cardHi })
		end
	end)
	b.MouseLeave:Connect(function()
		if not on then
			tween(b, { BackgroundColor3 = C.card })
		end
	end)
	b.MouseButton1Click:Connect(onClick)
	-- Подсветка выбранной кнопки
	return function(v)
		on = v
		tween(b, { BackgroundColor3 = v and C.on or C.card })
		st.Color = v and C.accent or C.stroke
		st.Transparency = v and 0.25 or 0.35
		badge.BackgroundColor3 = v and C.accent or C.track
		badge.TextColor3 = v and C.panel or C.dim
	end
end

-- Переключатель-«таблетка»: подпись слева, выключатель справа. Возвращает setOn(bool)
local function toggle(parent, key, text, color, order, onClick)
	local b = new("TextButton", { AutoButtonColor = false, Text = "", BackgroundColor3 = C.card, LayoutOrder = order }, parent)
	corner(b, 9)
	stroke(b, C.stroke, 0.35)
	local badge = new("TextLabel", {
		BackgroundColor3 = C.track, AnchorPoint = Vector2.new(0, 0.5), Position = UDim2.new(0, 9, 0.5, 0), Size = UDim2.fromOffset(28, 28),
		Text = key, FontFace = F.bold, TextSize = 15, TextColor3 = C.dim,
	}, b)
	corner(badge, 7)
	label(b, text, F.med, 18, C.text, { Position = UDim2.new(0, 47, 0, 0), Size = UDim2.new(1, -100, 1, 0) })
	local pill = new("Frame", { BackgroundColor3 = C.track, AnchorPoint = Vector2.new(1, 0.5), Position = UDim2.new(1, -10, 0.5, 0), Size = UDim2.fromOffset(44, 24) }, b)
	corner(pill, 12)
	local knob = new("Frame", { BackgroundColor3 = C.dim, AnchorPoint = Vector2.new(0, 0.5), Position = UDim2.new(0, 3, 0.5, 0), Size = UDim2.fromOffset(18, 18) }, pill)
	corner(knob, 9)
	b.MouseEnter:Connect(function()
		tween(b, { BackgroundColor3 = C.cardHi })
	end)
	b.MouseLeave:Connect(function()
		tween(b, { BackgroundColor3 = C.card })
	end)
	b.MouseButton1Click:Connect(onClick)
	-- Положение выключателя
	return function(v)
		tween(pill, { BackgroundColor3 = v and color or C.track })
		tween(knob, { Position = v and UDim2.new(1, -21, 0.5, 0) or UDim2.new(0, 3, 0.5, 0), BackgroundColor3 = v and C.white or C.dim })
	end
end

-- Ползунок: подпись, значение в «таблетке», дорожка с заливкой и ручкой. Тянешь — карта перестраивается
local function slider(parent, def, order)
	local lim = Builder.Limits[def.key]
	local row = new("Frame", { BackgroundTransparency = 1, Size = UDim2.new(1, 0, 0, 58), LayoutOrder = order }, parent)
	label(row, def.label, F.med, 18, C.text, { Size = UDim2.new(1, -110, 0, 26) })
	local valBox = new("Frame", {
		BackgroundColor3 = C.track, AnchorPoint = Vector2.new(1, 0), Position = UDim2.new(1, 0, 0, 0),
		Size = UDim2.fromOffset(0, 26), AutomaticSize = Enum.AutomaticSize.X,
	}, row)
	corner(valBox, 7)
	pad(valBox, 0, 9, 0, 9)
	local value = new("TextLabel", {
		BackgroundTransparency = 1, Size = UDim2.fromOffset(0, 26), AutomaticSize = Enum.AutomaticSize.X, RichText = true,
		Text = "", FontFace = F.bold, TextSize = 17, TextColor3 = C.text,
	}, valBox)
	-- невидимая зона захвата выше самой дорожки: удобнее попадать мышью
	local hit = new("TextButton", {
		Text = "", AutoButtonColor = false, BackgroundTransparency = 1,
		AnchorPoint = Vector2.new(0, 1), Position = UDim2.new(0, 0, 1, 0), Size = UDim2.new(1, 0, 0, 26),
	}, row)
	local bar = new("Frame", { BackgroundColor3 = C.track, AnchorPoint = Vector2.new(0, 0.5), Position = UDim2.new(0, 0, 0.5, 0), Size = UDim2.new(1, 0, 0, 8) }, hit)
	corner(bar, 4)
	local fill = new("Frame", { BackgroundColor3 = C.accent, Size = UDim2.fromScale(0.5, 1) }, bar)
	corner(fill, 4)
	new("UIGradient", { Color = ColorSequence.new(Color3.fromRGB(88, 170, 120), C.accent) }, fill)
	local knob = new("Frame", {
		BackgroundColor3 = C.white, AnchorPoint = Vector2.new(0.5, 0.5), Position = UDim2.fromScale(0.5, 0.5), Size = UDim2.fromOffset(20, 20), ZIndex = 2,
	}, bar)
	corner(knob, 13)
	new("UIStroke", { Color = C.accent, Thickness = 3 }, knob)

	local dragging = false
	-- Значение из положения курсора по X (с шагом ползунка)
	local function setFromX(x)
		local rel = math.clamp((x - bar.AbsolutePosition.X) / bar.AbsoluteSize.X, 0, 1)
		local v = lim.min + math.floor(rel * (lim.max - lim.min) / lim.step + 0.5) * lim.step
		if v ~= P[def.key] then
			P[def.key] = v
			constrain()
			dirty = true
			refreshUI()
		end
	end
	hit.InputBegan:Connect(function(input)
		if input.UserInputType == Enum.UserInputType.MouseButton1 or input.UserInputType == Enum.UserInputType.Touch then
			dragging = true
			tween(knob, { Size = UDim2.fromOffset(26, 26) })
			setFromX(input.Position.X)
		end
	end)
	UserInputService.InputChanged:Connect(function(input)
		if dragging and (input.UserInputType == Enum.UserInputType.MouseMovement or input.UserInputType == Enum.UserInputType.Touch) then
			setFromX(input.Position.X)
		end
	end)
	UserInputService.InputEnded:Connect(function(input)
		if dragging and (input.UserInputType == Enum.UserInputType.MouseButton1 or input.UserInputType == Enum.UserInputType.Touch) then
			dragging = false
			tween(knob, { Size = UDim2.fromOffset(20, 20) })
		end
	end)
	hit.MouseEnter:Connect(function()
		if not dragging then
			tween(knob, { Size = UDim2.fromOffset(23, 23) })
		end
	end)
	hit.MouseLeave:Connect(function()
		if not dragging then
			tween(knob, { Size = UDim2.fromOffset(20, 20) })
		end
	end)
	-- Перерисовка ползунка по текущему значению
	sliderRefs[def.key] = function()
		local rel = (P[def.key] - lim.min) / (lim.max - lim.min)
		fill.Size = UDim2.fromScale(rel, 1)
		knob.Position = UDim2.fromScale(rel, 0.5)
		value.Text = string.format('%d <font color="#7f8f89" size="14">studs</font>', math.floor(P[def.key] + 0.5))
	end
end

-- Сброс размеров к исходным (кнопка Reset и клавиша R)
local function resetDims()
	P = table.clone(Builder.Defaults)
	dirty = true
	refreshUI()
end

-- Собирает весь интерфейс редактора
local function buildUI()
	local gui = new("ScreenGui", { Name = "SanctuaryEditorUI", ResetOnSpawn = false, IgnoreGuiInset = true, ZIndexBehavior = Enum.ZIndexBehavior.Sibling }, player:WaitForChild("PlayerGui"))

	-- чёрные полосы баннера 4:1 (по реальному экрану, без масштаба)
	letterbox = new("Frame", { BackgroundTransparency = 1, Size = UDim2.fromScale(1, 1), Visible = false }, gui)
	local topBar = new("Frame", { BackgroundColor3 = Color3.fromRGB(10, 12, 13), BorderSizePixel = 0 }, letterbox)
	local botBar = new("Frame", { BackgroundColor3 = Color3.fromRGB(10, 12, 13), BorderSizePixel = 0, AnchorPoint = Vector2.new(0, 1), Position = UDim2.fromScale(0, 1) }, letterbox)
	bannerTag = label(letterbox, "4:1  BANNER FRAME", F.bold, 14, C.faint, {
		AnchorPoint = Vector2.new(0.5, 1), Size = UDim2.fromOffset(240, 18), TextXAlignment = Enum.TextXAlignment.Center,
	})

	-- остальной интерфейс масштабируется под высоту экрана
	local root = new("Frame", { BackgroundTransparency = 1, Size = UDim2.fromScale(1, 1) }, gui)
	local scale = new("UIScale", {}, root)
	-- Подгоняет полосы баннера и масштаб интерфейса под размер экрана
	local function layout()
		local vs = camera.ViewportSize
		local stripH = math.min(vs.Y, vs.X / 4)
		local bar = math.max(0, (vs.Y - stripH) / 2)
		topBar.Size = UDim2.new(1, 0, 0, bar)
		botBar.Size = UDim2.new(1, 0, 0, bar)
		bannerTag.Position = UDim2.new(0.5, 0, 0, bar - 6)
		local sc = math.clamp(vs.Y / 820, 0.9, 1.6)
		scale.Scale = sc
		root.Size = UDim2.fromScale(1 / sc, 1 / sc)
	end
	camera:GetPropertyChangedSignal("ViewportSize"):Connect(layout)
	layout()

	panel = new("Frame", {
		BackgroundColor3 = C.panel, BackgroundTransparency = 0.06, AnchorPoint = Vector2.new(0, 1),
		Position = UDim2.new(0, 18, 1, -18), Size = UDim2.fromOffset(410, 0), AutomaticSize = Enum.AutomaticSize.Y,
	}, root)
	corner(panel, 16)
	stroke(panel, C.stroke, 0.3)
	pad(panel, 16, 16, 16, 16)
	new("UIListLayout", { Padding = UDim.new(0, 12), SortOrder = Enum.SortOrder.LayoutOrder }, panel)

	-- шапка: акцентная полоса, название, подзаголовок, кнопка сворачивания
	local head = new("Frame", { BackgroundTransparency = 1, Size = UDim2.new(1, 0, 0, 46), LayoutOrder = 1 }, panel)
	local accentBar = new("Frame", { BackgroundColor3 = C.accent, Size = UDim2.fromOffset(5, 42), Position = UDim2.fromOffset(0, 2) }, head)
	corner(accentBar, 3)
	label(head, "WELL SANCTUARY", F.heavy, 24, C.text, { Position = UDim2.fromOffset(16, 0), Size = UDim2.new(1, -60, 0, 26) })
	label(head, "Level editor  ·  live rebuild", F.reg, 15, C.dim, { Position = UDim2.fromOffset(16, 27), Size = UDim2.new(1, -60, 0, 18) })
	local col = new("TextButton", {
		AutoButtonColor = false, BackgroundColor3 = C.card, AnchorPoint = Vector2.new(1, 0.5), Position = UDim2.new(1, 0, 0.5, 0),
		Size = UDim2.fromOffset(34, 34), Text = "–", FontFace = F.bold, TextSize = 22, TextColor3 = C.dim,
	}, head)
	corner(col, 17)
	stroke(col, C.stroke, 0.35)
	table.insert(previewHidden, head)

	body = new("Frame", { BackgroundTransparency = 1, Size = UDim2.new(1, 0, 0, 0), AutomaticSize = Enum.AutomaticSize.Y, LayoutOrder = 2 }, panel)
	new("UIListLayout", { Padding = UDim.new(0, 10), SortOrder = Enum.SortOrder.LayoutOrder }, body)
	col.MouseButton1Click:Connect(function()
		body.Visible = not body.Visible
		col.Text = body.Visible and "–" or "+"
	end)

	-- CAMERA: 5 видов + сброс размеров
	table.insert(previewHidden, section(body, "CAMERA", 1))
	local grid = new("Frame", { BackgroundTransparency = 1, Size = UDim2.new(1, 0, 0, 0), AutomaticSize = Enum.AutomaticSize.Y, LayoutOrder = 2 }, body)
	table.insert(previewHidden, grid)
	new("UIGridLayout", { CellSize = UDim2.new(0.5, -4, 0, 44), CellPadding = UDim2.fromOffset(8, 8), SortOrder = Enum.SortOrder.LayoutOrder }, grid)
	for i, v in VIEWS do
		viewButtons[v.id] = keyButton(grid, v.key, v.label, i, function()
			setView(v.id)
		end)
	end
	keyButton(grid, "R", "Reset sizes", #VIEWS + 1, resetDims)
	viewButtons.preview = keyButton(grid, "V", "Preview mode", #VIEWS + 2, function()
		togglePreview()
	end)

	-- DISPLAY: фигурки и луч
	section(body, "DISPLAY", 3)
	local tg = new("Frame", { BackgroundTransparency = 1, Size = UDim2.new(1, 0, 0, 0), AutomaticSize = Enum.AutomaticSize.Y, LayoutOrder = 4 }, body)
	new("UIGridLayout", { CellSize = UDim2.new(0.5, -4, 0, 44), CellPadding = UDim2.fromOffset(8, 8), SortOrder = Enum.SortOrder.LayoutOrder }, tg)
	toggleButtons.fig = toggle(tg, "F", "Figures", C.accent, 1, function()
		state.fig = not state.fig
		if current then
			applyToggles(current)
		end
		refreshUI()
	end)
	toggleButtons.beam = toggle(tg, "B", "Light beam", C.warm, 2, function()
		state.beam = not state.beam
		if current then
			applyToggles(current)
		end
		refreshUI()
	end)

	toggleButtons.rain = toggle(tg, "N", "Storm", Color3.fromRGB(120, 190, 255), 3, function()
		setRain(not state.rain)
	end)
	keyButton(tg, "L", "Lightning", 4, strike)

	-- DIMENSIONS: три ползунка
	section(body, "DIMENSIONS", 5)
	for i, def in SLIDERS do
		slider(body, def, 5 + i)
	end

	-- карточка со сводкой размеров и скоростью сборки
	local card = new("Frame", { BackgroundColor3 = C.card, Size = UDim2.new(1, 0, 0, 0), AutomaticSize = Enum.AutomaticSize.Y, LayoutOrder = 20 }, body)
	table.insert(previewHidden, card)
	corner(card, 10)
	stroke(card, C.stroke, 0.45)
	pad(card, 10, 12, 10, 12)
	new("UIGridLayout", { CellSize = UDim2.new(0.5, -6, 0, 22), CellPadding = UDim2.fromOffset(12, 2), SortOrder = Enum.SortOrder.LayoutOrder }, card)
	for i, key in { "court", "walls", "sunken", "well", "ring", "arch", "parts", "build" } do
		stats[key] = label(card, "", F.med, 15, C.text, { RichText = true, LayoutOrder = i })
	end

	-- подсказка по управлению (справа внизу)
	hint = new("Frame", {
		BackgroundColor3 = C.panel, BackgroundTransparency = 0.12, AnchorPoint = Vector2.new(1, 1), Position = UDim2.new(1, -18, 1, -18),
		Size = UDim2.fromOffset(0, 40), AutomaticSize = Enum.AutomaticSize.X,
	}, root)
	corner(hint, 12)
	stroke(hint, C.stroke, 0.35)
	pad(hint, 0, 14, 0, 14)
	label(hint, "", F.med, 16, C.dim, { Name = "Text", RichText = true, Size = UDim2.fromOffset(0, 40), AutomaticSize = Enum.AutomaticSize.X })
end

-- Пара «подпись — значение» для карточки сводки
local function stat(name, value)
	return string.format('<font color="#7f8f89">%s</font>  %s', name, value)
end

-- Обновляет подсветку кнопок, выключатели, ползунки, сводку и подсказку
refreshUI = function()
	if not panel then
		return
	end
	for id, setOn in viewButtons do
		-- в превью подсвечены кнопка Preview mode и текущий вид камеры (если сценарий на нём)
		setOn(id == mode or (mode == "preview" and id == preview.view))
	end
	toggleButtons.fig(state.fig)
	toggleButtons.beam(state.beam)
	toggleButtons.rain(state.rain)
	for _, f in sliderRefs do
		f()
	end
	if info then
		stats.court.Text = stat("Courtyard", "Ø" .. math.floor(P.D + 0.5))
		stats.walls.Text = stat("Walls", math.floor(P.H + 0.5) .. " +1.4")
		stats.sunken.Text = stat("Sunken", math.floor(info.Ht + 0.5) .. " studs")
		stats.well.Text = stat("Well", "Ø" .. info.W)
		stats.ring.Text = stat("Ring path", math.floor(info.ringW + 0.5) .. " wide")
		stats.arch.Text = stat("Arches", "14 × 22")
		stats.parts.Text = stat("Parts", tostring(info.parts))
		stats.build.Text = stat("Rebuild", math.floor(buildMs + 0.5) .. " ms")
	end
	-- клавиша зелёным, действие серым
	local function k(key, what)
		return string.format('<font color="#86d6a0"><b>%s</b></font> %s', key, what)
	end
	hint.Text.Text = mode == "player" and table.concat({ k("WASD", "walk"), k("1 · 2 · 3 · T", "views"), k("H", "hide UI") }, "      ")
		or table.concat({ k("RMB", "orbit"), k("MMB", "pan"), k("Wheel", "zoom"), k("P", "player"), k("H", "hide UI") }, "      ")
end

---------------------------------------------------------------- Превью (автоматический пролёт для записи видео)
-- V — старт/стоп. Панель остаётся и сама показывает, что меняется; скрыты подсказка,
-- меню Roblox и курсор. Сценарий идёт по кругу.

local StarterGui = game:GetService("StarterGui")
local paramTweens = {} -- плавные изменения размеров: key -> функция шага

-- Карточка превью (HUD): внизу по центру показывает, какая настройка сейчас меняется:
-- название, значение в стадах и ползунок, который едет вместе с картой; для грозы — переключатель.
-- Стоит по центру, чтобы попадать в кадр 16:9 при записи с широкого окна
local HUD_LABEL = { H = "Wall height", D = "Courtyard diameter", W = "Well diameter" }
local HUD_HOLD = 1.2 -- сколько секунд карточка висит после окончания изменения
local HUD_ENABLED = false -- карточка выключена: в превью остаётся панель редактора, её значения меняются сами
local hud = {}
do
	local gui = new("ScreenGui", { Name = "PreviewHUD", ResetOnSpawn = false, IgnoreGuiInset = true, DisplayOrder = 50, Enabled = false }, player:WaitForChild("PlayerGui"))
	local root = new("Frame", { BackgroundTransparency = 1, Size = UDim2.fromScale(1, 1) }, gui)
	local sc = new("UIScale", {}, root)
	-- масштаб под высоту экрана (как у панели редактора)
	local function layout()
		local s = math.clamp(camera.ViewportSize.Y / 820, 0.9, 1.8)
		sc.Scale = s
		root.Size = UDim2.fromScale(1 / s, 1 / s)
	end
	camera:GetPropertyChangedSignal("ViewportSize"):Connect(layout)
	layout()
	local card = new("CanvasGroup", {
		BackgroundColor3 = C.panel, BackgroundTransparency = 0.1, GroupTransparency = 1,
		AnchorPoint = Vector2.new(0.5, 1), Position = UDim2.new(0.5, 0, 1, -40), Size = UDim2.fromOffset(440, 84),
	}, root)
	corner(card, 14)
	pad(card, 14, 18, 14, 18)
	local title = label(card, "", F.bold, 20, C.text, { Size = UDim2.new(1, -150, 0, 28) })
	-- значение в «таблетке»
	local valBox = new("Frame", { BackgroundColor3 = C.track, AnchorPoint = Vector2.new(1, 0), Position = UDim2.new(1, 0, 0, 0), Size = UDim2.fromOffset(130, 28) }, card)
	corner(valBox, 8)
	local value = new("TextLabel", { BackgroundTransparency = 1, Size = UDim2.fromScale(1, 1), RichText = true, Text = "", FontFace = F.bold, TextSize = 19, TextColor3 = C.text }, valBox)
	-- ползунок
	local bar = new("Frame", { BackgroundColor3 = C.track, AnchorPoint = Vector2.new(0, 1), Position = UDim2.new(0, 0, 1, -6), Size = UDim2.new(1, 0, 0, 10) }, card)
	corner(bar, 5)
	local fill = new("Frame", { BackgroundColor3 = C.accent, Size = UDim2.fromScale(0.5, 1) }, bar)
	corner(fill, 5)
	new("UIGradient", { Color = ColorSequence.new(Color3.fromRGB(88, 170, 120), C.accent) }, fill)
	local knob = new("Frame", { BackgroundColor3 = C.white, AnchorPoint = Vector2.new(0.5, 0.5), Position = UDim2.fromScale(0.5, 0.5), Size = UDim2.fromOffset(22, 22), ZIndex = 2 }, bar)
	corner(knob, 11)
	new("UIStroke", { Color = C.accent, Thickness = 3 }, knob)
	-- переключатель (для грозы)
	local pill = new("Frame", { BackgroundColor3 = C.track, AnchorPoint = Vector2.new(1, 0.5), Position = UDim2.new(1, 0, 0.5, 0), Size = UDim2.fromOffset(52, 28), Visible = false }, card)
	corner(pill, 14)
	local pknob = new("Frame", { BackgroundColor3 = C.dim, AnchorPoint = Vector2.new(0, 0.5), Position = UDim2.new(0, 4, 0.5, 0), Size = UDim2.fromOffset(20, 20) }, pill)
	corner(pknob, 10)

	local curKey, token = nil, 0
	-- плавно показать/скрыть карточку
	local function show(v)
		TS:Create(card, TweenInfo.new(0.35, Enum.EasingStyle.Quad), { GroupTransparency = v and 0 or 1 }):Play()
	end
	-- ползунок и значение следуют за текущим размером карты каждый кадр
	RunService.RenderStepped:Connect(function()
		if curKey and gui.Enabled then
			local lim = Builder.Limits[curKey]
			local rel = math.clamp((P[curKey] - lim.min) / (lim.max - lim.min), 0, 1)
			fill.Size = UDim2.fromScale(rel, 1)
			knob.Position = UDim2.fromScale(rel, 0.5)
			value.Text = string.format('%d <font color="#7f8f89" size="15">studs</font>', math.floor(P[curKey] + 0.5))
		end
	end)
	-- Карточка с ползунком для размера key (H/D/W); скрывается через dur + HUD_HOLD секунд
	function hud.param(key, dur)
		token += 1
		local my = token
		curKey = key
		title.Text = HUD_LABEL[key] or key
		bar.Visible, valBox.Visible, pill.Visible = true, true, false
		card.Size = UDim2.fromOffset(440, 84)
		show(true)
		task.delay(dur + HUD_HOLD, function()
			if token == my then
				show(false)
			end
		end)
	end
	-- Карточка-переключатель: появляется, выключатель перещёлкивается в on, через hold секунд скрывается
	function hud.toggle(text, on, hold)
		token += 1
		local my = token
		curKey = nil
		title.Text = text
		bar.Visible, valBox.Visible, pill.Visible = false, false, true
		card.Size = UDim2.fromOffset(300, 56)
		-- сначала прежнее положение, потом щелчок
		pill.BackgroundColor3 = on and C.track or C.warm
		pknob.Position = on and UDim2.new(0, 4, 0.5, 0) or UDim2.new(1, -24, 0.5, 0)
		pknob.BackgroundColor3 = on and C.dim or C.white
		show(true)
		task.delay(0.5, function()
			if token ~= my then
				return
			end
			local ti = TweenInfo.new(0.25, Enum.EasingStyle.Quad)
			TS:Create(pill, ti, { BackgroundColor3 = on and C.warm or C.track }):Play()
			TS:Create(pknob, ti, { Position = on and UDim2.new(1, -24, 0.5, 0) or UDim2.new(0, 4, 0.5, 0), BackgroundColor3 = on and C.white or C.dim }):Play()
		end)
		task.delay(hold, function()
			if token == my then
				show(false)
			end
		end)
	end
	-- Включается только в режиме превью
	function hud.setEnabled(v)
		token += 1
		card.GroupTransparency = 1
		gui.Enabled = v and HUD_ENABLED
	end
end

-- Плавно переводит камеру к ракурсу to за dur секунд
-- view — имя вида из VIEWS (overview/eye/top/...), чтобы на панели подсветилась его кнопка; nil — свой ракурс превью
local function flyTo(to, dur, view)
	preview.view = view
	if refreshUI then
		refreshUI()
	end
	local from = { target = cam.target, yaw = cam.yaw, pitch = cam.pitch, dist = cam.dist, fov = cam.fov }
	local dy = to.yaw - from.yaw
	while dy > math.pi do
		dy -= 2 * math.pi
	end
	while dy < -math.pi do
		dy += 2 * math.pi
	end
	to.yaw = from.yaw + dy
	anim = planHump({ from = from, to = to, t0 = os.clock(), dur = dur })
end

-- Скорость облёта после перелёта (рад/с; минус — в другую сторону)
local function spin(v)
	preview.spin = v
end

-- Плавно меняет размер key (H/D/W) до значения to за dur секунд (карта перестраивается на лету)
local function tweenParam(key, to, dur)
	local from, t0 = P[key], os.clock()
	-- значение параметра в момент now (та же кривая, что ниже): трава смотрит на неё чуть вперёд
	paramRange[key] = function(now)
		local t = math.clamp((now - t0) / dur, 0, 1)
		local e = t < 0.5 and 4 * t * t * t or 1 - (-2 * t + 2) ^ 3 / 2
		return from + (to - from) * e
	end
	terrainDirty = true
	hud.param(key, dur) -- карточка с названием и ползунком внизу экрана
	paramTweens[key] = function(now)
		local t = math.min(1, (now - t0) / dur)
		local e = t < 0.5 and 4 * t * t * t or 1 - (-2 * t + 2) ^ 3 / 2
		P[key] = from + (to - from) * e
		constrain()
		dirty = true
		if t >= 1 then
			paramTweens[key] = nil
			paramRange[key] = nil
		end
	end
end
RunService.Heartbeat:Connect(function()
	local now = os.clock()
	for _, f in paramTweens do
		f(now)
	end
end)

-- Ракурсы превью (считаются от текущих размеров в момент перелёта)
local SHOTS = {
	-- внутри двора: камера низко у края двора смотрит через колодец на дальнюю стену;
	-- облёт идёт по кругу вокруг центра, не выходя из двора (для показа высоты стен)
	court = function()
		local R, H = P.D / 2, P.H
		local a = math.rad(150)
		return fromEye(Vector3.new(math.cos(a) * R * 0.78, 7, math.sin(a) * R * 0.78), Vector3.new(0, H * 0.32, 0), 72)
	end,
	-- с деревянного настила у восточной стены: приподнятый вид на двор и колодец
	walkway = function()
		local R, H = P.D / 2, P.H
		local a = math.rad(40)
		return fromEye(Vector3.new(math.cos(a) * (R - 5), 20, math.sin(a) * (R - 5)), Vector3.new(-R * 0.15, 3, -R * 0.1), 62)
	end,
	-- низко у бортика колодца, взгляд вверх на стены и ворота
	wellLow = function()
		local R, H = P.D / 2, P.H
		local rw = P.W / 2 + 7
		-- точка выбрана вдали от фигурки у колодца и от деревянного ворота
		return fromEye(Vector3.new(-6, 4.5, rw), Vector3.new(0, H * 0.55, -R), 70)
	end,
	well = function()
		return fromEye(Vector3.new(34, 28, 44), Vector3.new(0, 0, 0), 48)
	end,
	storm = function()
		local R, H = P.D / 2, P.H
		return fromEye(Vector3.new(R * 2.4, H * 1.6 + 20, R * 2.2), Vector3.new(0, H + 20, 0), 58)
	end,
	banner = function()
		local R, H = P.D / 2, P.H
		return fromEye(Vector3.new(-R * 0.18, H * 0.62, R * 0.93), Vector3.new(R * 0.03, H * 0.16, -R * 0.32), 42)
	end,
}

-- Сценарий одного круга превью (~95 с). Длительности — в секундах, меняй как удобно
local function runPreview()
	local w = task.wait
	-- 1. обзор в ясную погоду
	flyTo(viewDef("overview"), 3, "overview")
	spin(0.08)
	w(4)
	-- 2. диаметр двора
	tweenParam("D", 168, 6)
	w(7)
	tweenParam("D", 96, 6.5)
	w(7.5)
	tweenParam("D", 120, 4.5)
	w(5.5)
	-- 3. высота стен: изнутри двора, медленный облёт по кругу
	flyTo(SHOTS.court(), 3.5)
	spin(-0.06)
	w(3.5)
	tweenParam("H", 62, 5)
	w(6)
	tweenParam("H", 38, 5.5)
	w(6.5)
	tweenParam("H", 44, 4)
	w(5)
	-- 4. колодец крупно
	flyTo(SHOTS.well(), 3.5)
	spin(0.1)
	w(3.5)
	tweenParam("W", 34, 4.5)
	w(5.5)
	tweenParam("W", 14, 5)
	w(6)
	tweenParam("W", 22, 4)
	w(5)
	-- 4б. низко у колодца, взгляд вверх на стены и луч
	flyTo(SHOTS.wellLow(), 3)
	spin(0)
	w(5)
	-- 5. вид сверху
	flyTo(viewDef("top"), 4, "top")
	spin(0.06)
	w(7)
	-- 6. надвигается гроза: широкий план со стороны
	flyTo(SHOTS.storm(), 4.5)
	spin(0.045)
	setRain(true, true)
	hud.toggle("Storm", true, 3.5)
	w(8)
	strike()
	w(4)
	strike()
	w(4)
	-- 7. от глаз под дождём
	flyTo(viewDef("eye"), 4, "eye")
	spin(0.015)
	w(5)
	strike()
	w(4)
	-- 7б. с настила под дождём
	flyTo(SHOTS.walkway(), 3.5)
	spin(0)
	w(4)
	strike()
	w(3)
	-- 8. киношный ракурс через двор
	flyTo(SHOTS.banner(), 4)
	spin(0.02)
	w(4)
	strike()
	w(4)
	-- 9. гроза уходит, возврат к обзору
	setRain(false, true)
	hud.toggle("Storm", false, 3)
	flyTo(viewDef("overview"), 5, "overview")
	spin(0.07)
	w(10)
end

-- Скрывает/показывает весь интерфейс: панель, подсказку, меню Roblox, курсор
-- Панель редактора остаётся: в превью её ползунки и переключатели меняются сами
local function cleanScreen(hidden)
	panel.Visible = true
	body.Visible = true -- если панель была свёрнута, в превью её содержимое всё равно видно
	-- в превью остаются только DISPLAY и DIMENSIONS
	for _, o in previewHidden do
		o.Visible = not hidden
	end
	hint.Visible = not hidden
	letterbox.Visible = false
	UserInputService.MouseIconEnabled = not hidden
	pcall(function()
		StarterGui:SetCoreGuiEnabled(Enum.CoreGuiType.All, not hidden)
	end)
	pcall(function()
		StarterGui:SetCore("TopbarEnabled", not hidden)
	end)
end

-- Запускает или останавливает превью (кнопка Preview mode и клавиша V)
togglePreview = function()
	if preview.active then
		preview.active = false
		if preview.thread then
			task.cancel(preview.thread)
			preview.thread = nil
		end
		table.clear(paramTweens)
		table.clear(paramRange)
		hud.setEnabled(false)
		for k, v in P do
			P[k] = math.floor(v + 0.5)
		end
		dirty = true
		cleanScreen(false)
		setView("overview")
		return
	end
	-- старт: чистый экран, исходные размеры, ясная погода
	if mode == "player" then
		local cf = camera.CFrame
		local v = fromEye(cf.Position, cf.Position + cf.LookVector * 40, camera.FieldOfView)
		for k, x in v do
			cam[k] = x
		end
	end
	mode = "preview"
	preview.active = true
	hud.setEnabled(true)
	preview.cur = 0
	cleanScreen(true)
	P = table.clone(Builder.Defaults)
	dirty = true
	setRain(false)
	preview.thread = task.spawn(function()
		while preview.active do
			runPreview()
		end
	end)
end

-- клавиши V (превью), R (сброс размеров), N (гроза), L (молния)
UserInputService.InputBegan:Connect(function(input, processed)
	if processed then
		return
	end
	if input.KeyCode == Enum.KeyCode.V then
		togglePreview()
		return
	end
	if preview.active then
		return
	end
	if input.KeyCode == Enum.KeyCode.R then
		resetDims()
	elseif input.KeyCode == Enum.KeyCode.N then
		setRain(not state.rain)
	elseif input.KeyCode == Enum.KeyCode.L then
		strike()
	end
end)

---------------------------------------------------------------- Клавиши

UserInputService.InputBegan:Connect(function(input, processed)
	if processed then
		return
	end
	local k = input.KeyCode
	if preview.active then
		return -- во время превью работает только V (выход)
	end
	if k == Enum.KeyCode.One then
		setView("overview")
	elseif k == Enum.KeyCode.Two then
		setView("eye")
	elseif k == Enum.KeyCode.Three then
		setView("banner")
	elseif k == Enum.KeyCode.T then
		setView("top")
	elseif k == Enum.KeyCode.P then
		setView("player")
	elseif k == Enum.KeyCode.F then
		state.fig = not state.fig
		if current then
			applyToggles(current)
		end
		refreshUI()
	elseif k == Enum.KeyCode.B then
		state.beam = not state.beam
		if current then
			applyToggles(current)
		end
		refreshUI()
	elseif k == Enum.KeyCode.H then
		panel.Visible = not panel.Visible
		hint.Visible = panel.Visible
	end
end)

---------------------------------------------------------------- Старт

if not game:IsLoaded() then
	game.Loaded:Wait()
end
buildUI()
removeServerCopy()
rebuild()
-- если серверная копия доехала позже — тоже убираем
workspace.ChildAdded:Connect(function(c)
	if c.Name == "WellSanctuary" then
		task.defer(function()
			c:Destroy()
		end)
	end
end)
setView("overview")
-- страховка: террейн с сервера может доехать позже и лечь поверх своей травы — ещё две полные волны
for _, t in { 3, 8 } do
	task.delay(t, function()
		for _, tile in terrainTiles do
			tile.prev = nil -- забыть память кусков: переписать всё принудительно
		end
		terrainDirty = true
	end)
end

-- Пересборка во время перетаскивания не чаще ~16 раз в секунду
RunService.Heartbeat:Connect(function()
	if dirty and os.clock() - lastBuild > 0.06 then
		rebuild()
	end
	-- волна травы: каждый кадр перерисовывает следующие куски под текущие размеры.
	-- Если размеры поменялись, пока волна шла, после края она идёт снова от центра
	if info and (sweepAt > 0 or terrainDirty) then
		if sweepAt == 0 then
			sweepAt = 1
			terrainDirty = false
		end
		local last = math.min(#terrainTiles, sweepAt + TILES_PER_FRAME - 1)
		local ti = terrainInfo(info)
		for i = sweepAt, last do
			Builder.paintTerrainTile(ti, workspace.Terrain, terrainTiles[i])
		end
		sweepAt = last < #terrainTiles and last + 1 or 0
		lastPaint = os.clock()
	end
end)
