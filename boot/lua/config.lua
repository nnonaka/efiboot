--
-- /boot/loader.conf, read in Lua, the way FreeBSD's stand/lua/config.lua
-- reads it.
--
-- Their loader does everything with this file: the kernel to boot, the
-- modules to preload, the menu's timeout, the kernels it offers.  Here the
-- *loading* is C's -- src/fbsd_conf.c reads the same file when a FreeBSD
-- kernel is booted, and src/fbsd_moddep.c resolves what it asks for -- so
-- what this module is for is the other half: letting the menu see what the
-- file says.
--
-- What it understands, which is their syntax:
--
--	name="value"		quoted, single or double
--	name=value		unquoted, to end of line
--	name+=value		appended, with a space between
--	# anything		comment, to end of line
--	loader_conf_files	more files to read, in order
--
-- and of the keys, the ones a menu can act on:
--
--	autoboot_delay		the countdown, "NO" to wait for a key
--	kernel, kernels		which kernel, and which to offer
--	<module>_load="YES"	what will be preloaded
--
-- The rest are kept in config.vars for whatever wants them, since a
-- loader.conf is mostly tunables and those are the kernel's business, not
-- the menu's -- they reach the kernel through the C path as the environment
-- (doc/support-freebsd.md).
--

local config = {}

config.vars = {}
config.modules = {}

-- Which files have been read, so that a file named twice -- by
-- loader_conf_files and again by config.load() -- is read once.  FreeBSD's
-- config.lua keeps the same list for the same reason.
local done = {}

local function trim(s)
	return (s:gsub("^%s*(.-)%s*$", "%1"))
end

--
-- One "name=value" line.  The value may be quoted, and += appends.
--
local function line(s)
	local name, op, value

	s = s:gsub("#.*$", "")
	s = trim(s)
	if s == "" then
		return
	end

	name, op, value = s:match("^([%w_%.%-]+)%s*(%+?=)%s*(.*)$")
	if name == nil then
		return
	end

	value = trim(value)
	if value:sub(1, 1) == '"' and value:sub(-1) == '"' then
		value = value:sub(2, -2)
	elseif value:sub(1, 1) == "'" and value:sub(-1) == "'" then
		value = value:sub(2, -2)
	end

	if op == "+=" and config.vars[name] ~= nil then
		config.vars[name] = config.vars[name] .. " " .. value
	else
		config.vars[name] = value
	end

	local mod = name:match("^(.+)_load$")
	if mod ~= nil and value:upper() == "YES" then
		config.modules[#config.modules + 1] = mod
	end
end

--
-- Read one file, then whatever its loader_conf_files names -- which is how
-- a FreeBSD installation points at loader.conf.local and the files a
-- package drops in.  Each name is taken on the same device as the file that
-- named it, as the paths in it are absolute on the root file system.
--
function config.read(path, depth)
	if done[path] then
		return true
	end
	done[path] = true

	local text = loader.readfile(path)

	depth = depth or 0
	if text == nil or depth > 4 then
		return false
	end

	for s in text:gmatch("[^\n]*") do
		line(s)
	end

	local more = config.vars.loader_conf_files
	if more ~= nil then
		local dev = path:match("^([^:]*:)") or ""

		config.vars.loader_conf_files = nil
		for name in more:gmatch("%S+") do
			config.read(dev .. name, depth + 1)
		end
	end

	return true
end

--
-- The files FreeBSD's loader reads, in its order: /boot/defaults/loader.conf
-- first, which is where the installed defaults live and where
-- loader_conf_files names the rest, then loader.conf and loader.conf.local
-- for the installations that have no defaults file.
--
-- On the device the kernel would come from, not the loader's own: loader.conf
-- belongs to the system being booted, which is also how the C side finds it
-- (src/fbsd_conf.c takes it from the kernel's path).  "zfs" works as a device
-- here for the pool's own bootfs.
--
function config.load(dev)
	if dev == nil or dev == "" then
		return false
	end

	local ok = false

	for _, name in ipairs({ "/boot/defaults/loader.conf",
	    "/boot/loader.conf", "/boot/loader.conf.local" }) do
		if config.read(dev .. ":" .. name) then
			ok = true
		end
	end

	return ok
end

--
-- The countdown the file asks for, or nil.  "NO" means wait, which is a
-- timeout of -1 here, and ps-menu's own default stands when there is no
-- answer.
--
function config.delay()
	local v = config.vars.autoboot_delay

	if v == nil then
		return nil
	end
	if v:upper() == "NO" then
		return -1
	end

	return tonumber(v)
end

--
-- The kernels to offer: "kernel" is the one to boot, "kernels" the
-- alternatives, as in kernel="kernel" kernels="kernel.old".  Paths are
-- relative to /boot, as FreeBSD writes them.
--
function config.kernels()
	local list, seen = {}, {}

	local function add(name)
		if name ~= nil and name ~= "" and not seen[name] then
			seen[name] = true
			list[#list + 1] = name
		end
	end

	add(config.vars.kernel)
	if config.vars.kernels ~= nil then
		for name in config.vars.kernels:gmatch("[^%s,]+") do
			add(name)
		end
	end

	return list
end

return config
