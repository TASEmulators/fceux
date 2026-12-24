/* FCE Ultra - NES/Famicom Emulator
 *
 * Copyright notice for this file:
 *  Copyright (C) 2025 mjbudd77
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301  USA
 */
// LuaUi.h
//
// Qt widget access for Lua scripts. Widgets are owned by the GUI thread; every
// function here may be called from any thread and blocks until the GUI thread
// has performed the request. A caller on the emulator thread must release the
// emulator lock first, since GUI slots take that lock.
//
// Script values cross the Lua/Qt bridge as LuaUi::Value.
#pragma once

#include <cstddef>
#include <string>
#include <utility>
#include <vector>

class QDialog;
class QWidget;

namespace LuaUi
{
	// GUI thread only. The caller owns the dialog through its Qt parent.
	QDialog *createReferenceDialog(QWidget *parent);

	struct Value
	{
		enum Type { Nil, Bool, Number, String, List, Map };

		Type type = Nil;
		bool boolean = false;
		double number = 0.0;
		std::string string;
		std::vector<Value> list;
		std::vector< std::pair<std::string, Value> > map; // insertion order kept

		Value(void) = default;
		explicit Value(bool b) : type(Bool), boolean(b) {}
		explicit Value(double n) : type(Number), number(n) {}
		explicit Value(int n) : type(Number), number(n) {}
		explicit Value(const char *s) : type(String), string(s ? s : "") {}
		explicit Value(const std::string &s) : type(String), string(s) {}

		bool isNil(void) const { return type == Nil; }
		bool isString(void) const { return type == String; }
		bool isNumber(void) const { return type == Number; }
		bool isMap(void) const { return type == Map; }
		bool isList(void) const { return type == List; }

		const Value *find(const char *key) const;
		void set(const std::string &key, const Value &v);
		static Value newList(void) { Value v; v.type = List; return v; }
		static Value newMap(void) { Value v; v.type = Map; return v; }
	};

	// A widget signal that fired; delivered to the Lua callback registered with it.
	struct Event
	{
		int callbackRef = 0;
		int widgetId = 0;
		std::vector<Value> args;
	};

	// Create the manager on the GUI thread before any script runs.
	void init(void);

	// False when the build has no Qt UiTools module.
	bool available(void);

	bool onGuiThread(void);

	// Widget ids are > 0; 0 means failure, with the reason in err.
	int  createDialog(const Value &spec, std::string &err);
	int  loadUiFile(const std::string &path, std::string &err);

	// Child lookup by objectName, searching below the given widget. 0 if absent.
	int  findChild(int id, const std::string &name);

	bool getProperty(int id, const std::string &name, Value &out, std::string &err);
	bool setProperty(int id, const std::string &name, const Value &v, std::string &err);
	bool callMethod(int id, const std::string &name, const std::vector<Value> &args,
	                Value &ret, std::string &err);
	bool connectSignal(int id, const std::string &signal, int callbackRef, std::string &err);

	// action: "show", "hide", "close", "raise", "destroy", "adjustSize"
	bool widgetAction(int id, const std::string &action, std::string &err);
	// Modal exec of a QDialog; returns the dialog result code (-1 on error).
	int  execDialog(int id, std::string &err);

	bool isValid(int id);
	std::string objectName(int id);
	std::string className(int id);

	// Deletes every widget created by scripts and drops pending events.
	void destroyAll(void);

	// Pending signal events, in order. Lock free check followed by a drain.
	bool hasPendingEvents(void);
	std::vector<Event> takeEvents(void);

	// Keeps the GUI timer running so the script's ui.registerupdate function
	// is called even when no window exists.
	void setUpdateRegistered(bool enabled);

	// Blocking message box. type: ok|yesno|yesnocancel|okcancel|abortretryignore,
	// icon: message|question|warning|error. Returns the button name pressed.
	std::string messageBox(const std::string &text, const std::string &type, const std::string &icon);
	// Blocking file chooser; empty when cancelled.
	std::string fileDialog(bool save, const std::string &filter);
}
