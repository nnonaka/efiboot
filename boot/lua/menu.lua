--
-- The menu, as a module: what to offer, how to draw it, what to boot.
--
-- Modelled on the shape of FreeBSD's /boot/lua/menu.lua -- a list of
-- entries, drawn and then waited on, with a countdown -- but it is this
-- loader's own and much smaller.  FreeBSD's menu talks to FreeBSD's loader:
-- loader.getenv, config.lua, the kernel environment, the brand and logo
-- drawers.  None of that exists here.
--
-- The entries are what "lspart" lists, and what each one would boot is what
-- "ps-menu" would boot: both come from the loader, so there is one answer
-- to "what does this partition run" and it is not kept in two places.
--
-- See doc/support-lua.md.  Everything here can also be typed at the prompt.
--

local menu = {}

local config, configdev = nil, nil	-- loader.conf, read on the first draw

-- No table library in this build, so these two are by hand.
local function join(t, sep)
	local s = ""
	for i = 1, #t do
		s = s .. (i > 1 and sep or "") .. t[i]
	end
	return s
end

local function attrs(p)
	local a = {}
	if p.bootme then a[#a + 1] = "bootme" end
	if p.bootonce then a[#a + 1] = "bootonce" end
	if p.bootfailed then a[#a + 1] = "bootfailed" end
	return join(a, " ")
end

--
-- The bootable partitions, in the order lspart gives them, and which one is
-- the default: the gptboot rule, the same one the built-in ps-menu uses --
-- bootme and bootonce first, failing that bootme, failing that the first.
--
function menu.entries()
	local list, default = {}, 1

	for _, p in ipairs(loader.partitions()) do
		local cmd = p.ostype and loader.bootcommand(p.dev)
		if cmd then
			list[#list + 1] = {
				dev = p.dev,
				label = p.label,
				ostype = p.ostype,
				command = cmd,
				attrs = attrs(p),
				bootme = p.bootme,
				bootonce = p.bootonce,
			}
		end
	end

	--
	-- A ZFS pool is not a partition this loader can probe, so it is not
	-- in loader.partitions(); the entry is the environment the pool
	-- would boot, and "B" opens the rest of them.  The built-in ps-menu
	-- does the same thing in C.
	--
	if loader.bootenvs ~= nil then
		local bes = loader.bootenvs()
		local pick = nil

		for _, e in ipairs(bes) do
			if e.bootonce then pick = e break end
			if e.bootfs and pick == nil then pick = e end
		end
		if pick == nil then pick = bes[1] end

		if pick ~= nil then
			list[#list + 1] = {
				dev = "zfs",
				label = pick.name,
				ostype = "FreeBSD",
				command = "bootenv " .. pick.name,
				attrs = pick.bootonce and "bootonce" or
				    (pick.bootfs and "bootfs" or ""),
				bootme = false,
				bootonce = pick.bootonce,
				be = pick.name,
			}
		end
	end

	for i, e in ipairs(list) do
		if e.bootme and e.bootonce then
			return list, i
		end
	end
	for i, e in ipairs(list) do
		if e.bootme then
			return list, i
		end
	end

	return list, default
end

--
-- The boot environments, if this machine has any.  They are not partitions,
-- so they are not in the list above; the submenu is bootenv.lua, beside
-- this file.
--
local function bootenvs()
	if loader.bootenvs == nil then
		return 0		-- built without ZFS
	end
	return #loader.bootenvs()
end

--
-- What /boot/loader.conf says, if there is one: FreeBSD keeps the menu's
-- timeout, the kernel to boot and the modules to preload in that file, and
-- config.lua reads it the way theirs does.
--
function menu.config(dev)
	if menu.dir == nil or dev == nil then
		return nil
	end
	if config == nil or configdev ~= dev then
		config = loader.dofile(menu.dir .. "config.lua")
		configdev = dev
		config.load(dev)
	end

	return config
end

function menu.draw(list, default, seconds)
	local v = loader.version()

	loader.clear()
	loader.printf("\n   %s\n   Revision %s\n\n", v.name, v.rev)

	for i, e in ipairs(list) do
		loader.printf("   %s %d. %-6s %-16s %-8s %s\n",
		    i == default and "->" or "  ", i, e.dev,
		    e.label ~= "" and e.label or "-", e.ostype, e.attrs)
	end

	loader.printf("\n   %s\n", list[default].command)

	--
	-- What loader.conf asks for, when there is one: the kernel it names
	-- and the modules it will preload.  Shown, not chosen -- the loading
	-- is the C side's, in src/fbsd_conf.c.
	--
	local cfg = menu.config(list[default].dev)
	if cfg ~= nil then
		local ks = cfg.kernels()

		if #ks > 0 then
			loader.printf("   kernel:  %s\n", join(ks, " "))
		end
		if #cfg.modules > 0 then
			loader.printf("   modules: %s\n",
			    join(cfg.modules, " "))
		end
	end
	if bootenvs() > 0 then
		loader.printf("\n   B. boot environments (%d)\n", bootenvs())
	end
	loader.printf("\n   1-%d to choose, RETURN to boot, any other key for "
	    .. "the prompt", #list)
	if seconds then
		loader.printf("   %ds", seconds)
	end
	loader.printf("\n")
end

--
-- Draw, count down, boot what was chosen.  Returns false when there was
-- nothing to offer or the user asked for the prompt, so that the caller can
-- let the loader carry on as it would have -- which is what the built-in
-- ps-menu does too.
--
function menu.run(timeout)
	local list, default = menu.entries()
	local cfg = #list > 0 and menu.config(list[default].dev) or nil

	local wait = false		-- autoboot_delay="NO": no countdown

	if cfg ~= nil then
		local d = cfg.delay()

		if d ~= nil and d >= 0 then
			timeout = d		-- autoboot_delay=N
		elseif d ~= nil then
			timeout, wait = 86400, true
		end
	end

	if #list == 0 then
		return false
	end

	for left = timeout, 0, -1 do
		menu.draw(list, default, not wait and left or nil)

		local key = loader.getkey(1)
		local n = tonumber(key)

		if key == "\r" or key == "\n" then
			break
		elseif n and n >= 1 and n <= #list then
			default = n
			break
		elseif (key == "b" or key == "B") and bootenvs() > 0 then
			local path = menu.dir or "/boot/lua/"
			local be = loader.dofile(path .. "bootenv.lua")

			be.run()		-- returns if nothing was booted
		elseif key ~= "" then
			loader.printf("\n")
			return false
		end
	end

	local e = list[default]
	loader.printf("\n   booting %s (%s)\n\n", e.be or e.dev, e.ostype)

	-- Does not come back unless the boot failed.  The GPT write-back
	-- happens inside loader.boot(), and a ZFS bootonce is taken by the
	-- bootenv command, exactly as at the prompt.
	if e.be ~= nil then
		loader.command(e.command)
	else
		loader.boot(e.dev)
	end

	return false
end

return menu
