--
-- What this loader runs by itself when there is a menu to show, named after
-- FreeBSD's /boot/lua/loader.lua, which is where their loader starts.
--
-- Put it, with menu.lua beside it, in /boot/lua -- on the ESP, or on the
-- device the kernel is expected on; "make esp EFIBOOT_LUA=yes" installs
-- both.  It then runs in place of the built-in ps-menu, and editing it is
-- how the menu changes, which is the point of having Lua here at all.
--
-- Run by hand with "lua fs0:\boot\lua\loader.lua", or from boot.cfg with
-- "lua=fs0:\boot\lua\loader.lua".  See doc/support-lua.md.
--

-- The loader hands a script its own path, so that a module beside it can be
-- found whichever device and spelling it was reached by.
local path = ...
local dir = path and path:match("^(.*[/\\])") or "/boot/lua/"

local menu = loader.dofile(dir .. "menu.lua")

-- so that the boot-environment submenu is found beside it
menu.dir = dir

menu.run(10)

-- menu.run() returns when there was nothing to offer, when the user asked
-- for the prompt, or when a boot failed.  Returning from here lets the
-- loader carry on exactly as it would have without this script.
