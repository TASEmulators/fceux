-- Exercises the Lua ui library (Qt dialogs built from Lua tables and .ui files).
-- Driven by tests/gui/test_lua_ui.py, which reads the markers appended to the
-- file named by $FCEUX_LUA_UI_RESULT. Not meant to be run by hand: after about
-- 90 frames it raises an error on purpose to check callback error handling.
-- For an interactive demonstration use luaScripts/UiDialogExample.lua.
--
-- The script starts before a ROM is loaded, so the callbacks fired in the setup
-- phase are delivered by the GUI timer. After the harness loads a ROM the main
-- loop runs on the emulator thread and talks to the widgets from there.
local resultPath = os.getenv("FCEUX_LUA_UI_RESULT") or "lua_ui_result.txt"
local out = assert(io.open(resultPath, "w"))

local function log(...)
	local parts = {}
	for i = 1, select("#", ...) do
		local value = select(i, ...)
		parts[#parts + 1] = tostring(value)
	end
	out:write(table.concat(parts, " "), "\n")
	out:flush()
end

local function check(cond, what)
	if not cond then
		error("check failed: " .. what, 2)
	end
end

if not ui.available() then
	log("SKIP ui library unavailable")
	return
end

local clicks = 0
local lastValue = nil
local dlg, designer

local function setup()
	dlg = ui.dialog{
		title = "Lua UI Test", layout = "vbox",
		{ class = "label", name = "status", text = "idle", alignment = "AlignRight|AlignVCenter" },
		{ layout = "form",
			{ class = "spinbox", name = "speed", label = "Speed", minimum = 1, maximum = 9, value = 3 },
			{ class = "combobox", name = "mode", label = "Mode", items = { "a", "b", "c" }, currentIndex = 1 },
		},
		{ class = "QCheckBox", name = "flag", text = "Flag", checked = true },
		{ class = "QSlider", name = "slider", orientation = "Horizontal", maximum = 100 },
		{ class = "tabs", name = "tabs",
			{ class = "page", name = "page1", tab = "One", layout = "grid", columns = 2,
				{ class = "label", text = "r0c0" }, { class = "label", text = "r0c1" },
				{ class = "lineedit", name = "line", text = "hello", colspan = 2 },
			},
			{ class = "page", name = "page2", tab = "Two",
				{ class = "listwidget", name = "list", items = { "x", "y" } },
			},
		},
		{ layout = "hbox",
			{ class = "button", name = "apply", text = "Apply",
				on = { clicked = function(w)
					clicks = clicks + 1
					dlg.status.text = "clicked " .. clicks
					log("CLICK", clicks, w:name())
				end } },
			{ stretch = 1 },
			-- Named like a handle method on purpose: reachable through :widget().
			{ class = "button", name = "close", text = "Close" },
			{ class = "button", name = "boom", text = "Boom", visible = false,
				on = { clicked = function()
					error("intentional error from lua_ui_test.lua (callback error handling check)")
				end } },
		},
	}

	check(dlg:class() == "QDialog", "root class")
	check(dlg.title == "Lua UI Test", "title alias")
	check(dlg.speed.value == 3, "spinbox initial value")
	dlg.speed.value = 7
	check(dlg.speed:get("value") == 7, "spinbox set/get")
	check(dlg.mode.currentText == "b", "combobox currentText")
	check(dlg.mode.count == 3, "combobox count")
	dlg.mode:call("addItem", "d")
	check(dlg.mode.count == 4, "combobox addItem")
	check(dlg.mode.items[4] == "d", "combobox items")
	check(dlg.flag.checked == true, "checkbox checked")
	dlg.flag.checked = false
	check(dlg.flag.checked == false, "checkbox unchecked")
	check(dlg.slider.orientation == "Horizontal", "enum property read")
	dlg.slider:set("orientation", "Qt::Vertical")
	check(dlg.slider.orientation == "Vertical", "scoped enum write")
	local align = dlg.status.alignment
	check(align:find("AlignVCenter", 1, true) and (align:find("AlignRight", 1, true) or align:find("AlignTrailing", 1, true)),
		"flags property: " .. tostring(align))
	check(dlg.tabs.count == 2, "tab count")
	check(dlg.tabs:call("tabText", 1) == "Two", "tab text")
	check(dlg.line.text == "hello", "nested grid child")
	check(dlg.list.count == 2, "list items")
	check(type(dlg.close) == "function", "method shadows child name")
	check(dlg:widget("close"):class() == "QPushButton", "child via :widget()")
	check(dlg.missing == nil, "missing child is nil")
	check(dlg.status.nothing == nil, "missing property is nil")

	local ok, err = pcall(function() dlg.status:set("bogus", 1) end)
	check(not ok and tostring(err):find("no property", 1, true), "bad property errors: " .. tostring(err))
	ok, err = pcall(ui.dialog, { { class = "QNoSuchWidget" } })
	check(not ok and tostring(err):find("dialog[1]", 1, true), "bad class error path: " .. tostring(err))

	dlg.speed:on("valueChanged", function(w, v)
		lastValue = v
		log("VALUE", v)
	end)
	dlg:widget("close"):on("clicked", function()
		dlg:hide()
		log("HIDDEN")
	end)
	dlg:show()
	check(dlg.visible == true, "visible after show")

	-- A Qt Designer file next to this script.
	designer = ui.load("lua_ui_test.ui")
	check(designer.greeting.text == "Hello from Designer", "ui file label")
	designer.greeting.text = "changed"
	check(designer.greeting.text == "changed", "ui file set")
	designer.go:on("clicked", function() log("UI_FILE_CLICK") end)
	designer.go:call("click")
	check(designer:valid(), "ui file handle valid")
end

local ok, err = pcall(setup)
if not ok then
	log("SETUP_FAIL", err)
	return
end
log("SETUP_OK")

-- Fired before any ROM runs: delivered by the GUI timer.
dlg.apply:call("click")
dlg.speed.value = 5

local frame = 0
while true do
	emu.frameadvance()
	frame = frame + 1
	if frame == 1 then
		-- Now on the emulator thread with the emulator lock held.
		local ok2, err2 = pcall(function()
			dlg.status.text = "frame " .. frame
			check(dlg.status.text == "frame 1", "emulator thread set/get")
			dlg.apply:call("click")
			dlg.speed.value = 9
		end)
		if ok2 then
			log("FRAME_OK")
		else
			log("FRAME_FAIL", err2)
		end
	elseif frame == 30 then
		dlg:widget("close"):call("click")
	elseif frame == 60 then
		designer:destroy()
		log("DONE", clicks, lastValue, tostring(designer:valid()))
	elseif frame == 90 then
		-- An error in a signal callback stops the script and closes its dialogs.
		dlg.boom:call("click")
	end
end
