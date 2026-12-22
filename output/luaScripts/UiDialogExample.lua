-- UiDialogExample.lua
--
-- Demonstrates the Qt "ui" library of the Qt/SDL build: a dialog built from a
-- Lua table with tabs, a form, a grid, a list and a table, plus signal
-- callbacks and per-frame property updates. Works with any ROM.
--
-- See the Qt GUI guide, "Lua Dialogs (ui library)", for the full reference.

if not ui or not ui.available() then
	print("This build of FCEUX has no ui library (Qt UiTools missing).")
	return
end

local watchAddr = 0x0000
local history = {}

local dlg = ui.dialog{
	title = "Lua UI Example", layout = "vbox",
	{ class = "tabs", name = "tabs",
		-- Tab 1: a form that reads and writes one RAM address.
		{ class = "page", tab = "Memory", layout = "form",
			{ class = "lineedit", name = "addr", label = "Address (hex)", text = "0000", maxLength = 4 },
			{ class = "label", name = "current", label = "Current value", text = "-" },
			{ class = "spinbox", name = "newValue", label = "New value", minimum = 0, maximum = 255 },
			{ class = "checkbox", name = "freeze", label = "", text = "Freeze to new value" },
			{ layout = "hbox", label = "",
				{ class = "button", name = "write", text = "Write once" },
				{ stretch = 1 },
			},
		},
		-- Tab 2: a grid of controls and a progress bar bound to the frame count.
		{ class = "page", tab = "Controls", layout = "grid", columns = 2,
			{ class = "label", text = "Speed" },
			{ class = "combobox", name = "speed", items = { "normal", "turbo", "maximum" } },
			{ class = "label", text = "Frame" },
			{ class = "progressbar", name = "frameBar", minimum = 0, maximum = 59, textVisible = true },
			{ class = "label", text = "Slider" },
			{ class = "slider", name = "slider", orientation = "Horizontal", maximum = 100, value = 50 },
			{ class = "label", name = "sliderValue", text = "50", colspan = 2, alignment = "AlignHCenter" },
			{ class = "button", name = "pause", text = "Pause / Resume", colspan = 2 },
		},
		-- Tab 3: item widgets.
		{ class = "page", tab = "Items", layout = "hbox",
			{ class = "listwidget", name = "log" },
			{ class = "tablewidget", name = "regs", rowCount = 4, columnCount = 2,
				horizontalHeaderLabels = { "Register", "Value" } },
		},
	},
	{ class = "label", name = "status", text = "Ready", alignment = "AlignRight" },
}

-- Callbacks receive the widget handle first, then the signal arguments.
dlg.addr:on("editingFinished", function(w)
	local parsed = tonumber(w.text, 16)
	if parsed and parsed >= 0 and parsed <= 0xFFFF then
		watchAddr = parsed
		dlg.status.text = string.format("Watching $%04X", watchAddr)
	else
		dlg.status.text = "Invalid address"
		w.text = string.format("%04X", watchAddr)
	end
end)

dlg.write:on("clicked", function()
	memory.writebyte(watchAddr, dlg.newValue.value)
	dlg.log:call("addItem", string.format("$%04X <- %d", watchAddr, dlg.newValue.value))
end)

dlg.speed:on("currentIndexChanged", function(w, index)
	emu.speedmode(w.currentText)
	dlg.status.text = "Speed: " .. w.currentText
end)

dlg.slider:on("valueChanged", function(w, value)
	dlg.sliderValue.text = tostring(value)
end)

dlg.pause:on("clicked", function()
	if emu.paused() then emu.unpause() else emu.pause() end
end)

-- Closing the window with its title bar button hides it; stop the script instead.
dlg:on("finished", function()
	dlg.status.text = "Hidden; stop the script to remove the dialog"
end)

local regNames = { "pc", "a", "x", "y" }
for i, name in ipairs(regNames) do
	dlg.regs:call("setItem", i - 1, 0, name:upper())
end
dlg.regs:call("resizeColumnsToContents")
dlg:call("resize", 420, 320)
dlg:show()

-- Runs about every 20 ms on the GUI thread with the emulator lock held, so
-- widget access here is direct. Use it for display refresh instead of the
-- main loop, which pays a GUI round trip per widget access.
local ticks = 0
ui.registerupdate(function()
	ticks = ticks + 1
	dlg.current.text = tostring(memory.readbyte(watchAddr))
	dlg.frameBar.value = emu.framecount() % 60
	if ticks % 10 == 0 then
		for i, name in ipairs(regNames) do
			dlg.regs:call("setItem", i - 1, 1, string.format("%X", memory.getregister(name)))
		end
	end
end)

-- The main loop still owns anything that must happen on a specific frame.
-- Callbacks cannot call emu.frameadvance(); they set state and the loop acts.
while true do
	emu.frameadvance()

	if dlg.freeze.checked then
		memory.writebyte(watchAddr, dlg.newValue.value)
	end
end
