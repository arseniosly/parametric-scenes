-- Runs the compiled generator in Lune (no Roblox) and prints a checksum to compare with Node.
local fs = require("@lune/fs")
local luau = require("@lune/luau")
local process = require("@lune/process")
local root = process.args[1] -- path to out/shared
local cache = {}
local TS = {}
local function node(path) return { path = path } end
local function load(path)
	if cache[path] then return cache[path] end
	local file = fs.isFile(path .. ".luau") and path .. ".luau" or path .. "/init.luau"
	local selfNode = node(path)
	local env = setmetatable({ script = selfNode, game = { GetService = function() return node("@RS") end } }, { __index = _G })
	local G = setmetatable({}, { __index = function(_, k) if type(k) == "table" then return TS end return _G[k] end })
	env._G = G
	local src = fs.readFile(file):gsub("local TS = require%b()", "local TS = _G[script]")
	local fn = luau.load(src, { debugName = file, environment = env })
	local result = fn()
	cache[path] = result
	return result
end
function TS.import(scr, parent, ...)
	local base = parent.path
	for _, seg in { ... } do base = base .. "/" .. seg end
	base = base:gsub("^@RS/ParametricScenes", root)
	return load(base)
end
-- Parent of a module: for init modules it's the folder above, for files it's the folder.
local function parentOf(path) return path:match("^(.*)/[^/]+$") end
local oldLoad = load
load = function(path)
	return oldLoad(path)
end
-- script.Parent support
local mt = { __index = function(t, k) if k == "Parent" then return node(parentOf(t.path)) end end }
node = function(path) return setmetatable({ path = path }, mt) end

local scene = load(root .. "/scene-well").default
for _, over in { {}, { D = 90, H = 36, W = 12 }, { D = 180, H = 64, W = 36 } } do
	local p = { H = 44, D = 120, W = 22 }
	for k, v in over do p[k] = v end
	if scene.constrain then scene.constrain(p) end
	local out = scene.build(p)
	local n, sum = #out.prims, 0
	for i, pr in out.prims do
		for j, v in pr.cf do sum += v * ((i + j) % 7 + 1) end
		for j, v in pr.size do sum += v * (j + 1) end
		for j, v in pr.color do sum += v end
	end
	print(string.format("D=%d H=%d W=%d parts=%d sum=%.6f", p.D, p.H, p.W, n, sum))
end
