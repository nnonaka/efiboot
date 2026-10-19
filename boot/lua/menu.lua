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

	if #list == 0 then
		return false
	end

	for left = timeout, 0, -1 do
		menu.draw(list, default, left)

		local key = loader.getkey(1)
		local n = tonumber(key)

		if key == "\r" or key == "\n" then
			break
		elseif n and n >= 1 and n <= #list then
			default = n
			break
		elseif key ~= "" then
			loader.printf("\n")
			return false
		end
	end

	local e = list[default]
	loader.printf("\n   booting %s (%s)\n\n", e.dev, e.ostype)

	-- Does not come back unless the boot failed.  The GPT write-back
	-- happens inside this, exactly as it does for ps-menu.
	loader.boot(e.dev)

	return false
end

return menu
