--
-- The boot-environment submenu, the one FreeBSD's loader draws from
-- stand/lua/core.lua and menu.lua.
--
--    Boot environments
--
--      1. zroot/ROOT/default                     bootfs
--    ->2. zroot/ROOT/13.2-RELEASE                bootonce
--      3. zroot/ROOT/14.0-RELEASE
--
--    1-3 to boot one, RETURN to go back            page 1/1
--
-- A boot environment is a dataset under <pool>/ROOT holding a whole system;
-- booting one is how FreeBSD rolls an upgrade back.  The entries come from
-- loader.bootenvs(), which is what "bootenv" lists, and booting goes through
-- the same command, so a bootonce is taken exactly as it would be at the
-- prompt -- see doc/support-freebsd.md.
--
-- Pages, because a machine that uses boot environments at all tends to
-- collect them, and FreeBSD's menu pages them too.
--

local be = {}

local PERPAGE = 9		-- one digit each, as the main menu has

local function marks(e)
	if e.bootonce then return "bootonce" end
	if e.bootfs then return "bootfs" end
	return ""
end

--
-- Which one is offered first: a bootonce if the pool has one, else the
-- bootfs.  The same order the loader itself takes them in.
--
function be.entries()
	local list, default = loader.bootenvs(), 1

	for i, e in ipairs(list) do
		if e.bootonce then
			return list, i
		end
	end
	for i, e in ipairs(list) do
		if e.bootfs then
			default = i
		end
	end

	return list, default
end

function be.draw(list, default, page, pages)
	local first = (page - 1) * PERPAGE + 1
	local last = first + PERPAGE - 1

	if last > #list then
		last = #list
	end

	loader.clear()
	loader.printf("\n   Boot environments\n\n")

	for i = first, last do
		loader.printf("   %s%d. %-40s %s\n",
		    i == default and "->" or "  ", i - first + 1,
		    list[i].name, marks(list[i]))
	end

	loader.printf("\n   1-%d to boot one, RETURN to go back",
	    last - first + 1)
	if pages > 1 then
		loader.printf("            page %d/%d", page, pages)
	end
	loader.printf("\n")
end

--
-- Show them and wait.  Returns when the user goes back, and does not return
-- at all when one boots.
--
function be.run()
	local list, default = be.entries()
	local page, pages = 1, 1

	if #list == 0 then
		return false
	end

	pages = (#list + PERPAGE - 1) // PERPAGE
	page = (default - 1) // PERPAGE + 1

	while true do
		be.draw(list, default, page, pages)

		local key = loader.getkey(60)
		local n = tonumber(key)

		if key == "\r" or key == "\n" or key == "" then
			return false			-- back, or bored
		elseif n and n >= 1 and n <= PERPAGE then
			local idx = (page - 1) * PERPAGE + n
			if list[idx] then
				loader.printf("\n   booting %s\n\n",
				    list[idx].name)
				loader.command("bootenv " .. list[idx].name)
				return false		-- only if it failed
			end
		elseif (key == "n" or key == " ") and pages > 1 then
			page = page % pages + 1
		elseif key == "p" and pages > 1 then
			page = (page - 2) % pages + 1
		else
			return false
		end
	end
end

return be
