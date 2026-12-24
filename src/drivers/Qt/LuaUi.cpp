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
// LuaUi.cpp
//
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <deque>
#include <functional>
#include <map>
#include <mutex>

#include <QAbstractItemView>
#include <QApplication>
#include <QBoxLayout>
#include <QColor>
#include <QClipboard>
#include <QComboBox>
#include <QDateTime>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDockWidget>
#include <QDoubleSpinBox>
#include <QFile>
#include <QFileDialog>
#include <QFont>
#include <QFormLayout>
#include <QFrame>
#include <QGridLayout>
#include <QHeaderView>
#include <QIcon>
#include <QKeySequence>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMainWindow>
#include <QMessageBox>
#include <QMetaEnum>
#include <QMetaMethod>
#include <QMetaObject>
#include <QMetaProperty>
#include <QModelIndex>
#include <QPixmap>
#include <QPointer>
#include <QPushButton>
#include <QScopedPointer>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QSpacerItem>
#include <QSpinBox>
#include <QSplitter>
#include <QTextBrowser>
#include <QTextBlock>
#include <QTextLayout>
#include <QStackedWidget>
#include <QTableWidget>
#include <QTabWidget>
#include <QThread>
#include <QTimer>
#include <QToolBox>
#include <QTreeWidget>
#include <QUrl>
#include <QVariant>
#include <QWidget>

#ifdef __QT_UI_TOOLS__
#include <QUiLoader>
#endif

#include "../../fceu.h"
#include "../../fceulua.h"

#include "Qt/LuaUi.h"
#include "Qt/LuaSourceDebugger.h"
#include "Qt/ConsoleWindow.h"
#include "Qt/ConsoleUtilities.h"
#include "Qt/fceuWrapper.h"

namespace LuaUi
{
//----------------------------------------------------
// Value helpers
//----------------------------------------------------
const Value *Value::find(const char *key) const
{
	if (type != Map)
	{
		return nullptr;
	}
	for (const auto &kv : map)
	{
		if (kv.first == key)
		{
			return &kv.second;
		}
	}
	return nullptr;
}

void Value::set(const std::string &key, const Value &v)
{
	type = Map;
	for (auto &kv : map)
	{
		if (kv.first == key)
		{
			kv.second = v;
			return;
		}
	}
	map.emplace_back(key, v);
}

static const char *valueTypeName(const Value &v)
{
	switch (v.type)
	{
		case Value::Nil:    return "nil";
		case Value::Bool:   return "boolean";
		case Value::Number: return "number";
		case Value::String: return "string";
		case Value::List:   return "list";
		case Value::Map:    return "table";
	}
	return "?";
}

//----------------------------------------------------
// Qt version shims
//----------------------------------------------------
static QVariant variantOfType(int typeId, const void *copy)
{
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
	return QVariant(QMetaType(typeId), copy);
#else
	return QVariant(typeId, copy);
#endif
}

static bool convertVariant(QVariant &v, int typeId)
{
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
	return v.convert(QMetaType(typeId));
#else
	return v.convert(typeId);
#endif
}

static const char *typeName(int typeId)
{
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
	const char *name = QMetaType(typeId).name();
#else
	const char *name = QMetaType::typeName(typeId);
#endif
	return name ? name : "unknown";
}

static bool typeIsEnum(int typeId)
{
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
	return (QMetaType(typeId).flags() & QMetaType::IsEnumeration) != 0;
#else
	return (QMetaType::typeFlags(typeId) & QMetaType::IsEnumeration) != 0;
#endif
}

// Meta object of the Qt namespace, for Qt::* enums and flags.
static const QMetaObject *qtNamespaceMetaObject(void)
{
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
	return &Qt::staticMetaObject;
#else
	return qt_getQtMetaObject();
#endif
}

//----------------------------------------------------
// Value <-> QVariant
//----------------------------------------------------
static QString toQString(const Value &v)
{
	switch (v.type)
	{
		case Value::String: return QString::fromUtf8(v.string.c_str());
		case Value::Number:
			if (std::floor(v.number) == v.number && std::fabs(v.number) < 1e15)
			{
				return QString::number(static_cast<qlonglong>(v.number));
			}
			return QString::number(v.number);
		case Value::Bool:   return v.boolean ? "true" : "false";
		default: break;
	}
	return QString();
}

static QStringList toStringList(const Value &v)
{
	QStringList out;
	if (v.type == Value::List || v.type == Value::Map)
	{
		for (const Value &item : v.list)
		{
			out.append(toQString(item));
		}
	}
	else if (v.type != Value::Nil)
	{
		out.append(toQString(v));
	}
	return out;
}

static bool numberAt(const Value &v, size_t idx, const char *key, double &out)
{
	const Value *item = nullptr;

	if (v.type == Value::List && idx < v.list.size())
	{
		item = &v.list[idx];
	}
	else if (v.type == Value::Map)
	{
		item = v.find(key);
	}
	if (item == nullptr || item->type != Value::Number)
	{
		return false;
	}
	out = item->number;
	return true;
}

static QVariant naturalVariant(const Value &v)
{
	switch (v.type)
	{
		case Value::Nil:
			return QVariant();
		case Value::Bool:
			return QVariant(v.boolean);
		case Value::Number:
			if (std::floor(v.number) == v.number && std::fabs(v.number) < 2147483648.0)
			{
				return QVariant(static_cast<int>(v.number));
			}
			return QVariant(v.number);
		case Value::String:
			return QVariant(QString::fromUtf8(v.string.c_str()));
		case Value::List:
		{
			bool allStrings = !v.list.empty();
			for (const Value &item : v.list)
			{
				allStrings = allStrings && (item.type == Value::String);
			}
			if (allStrings)
			{
				return QVariant(toStringList(v));
			}
			QVariantList list;
			for (const Value &item : v.list)
			{
				list.append(naturalVariant(item));
			}
			return QVariant(list);
		}
		case Value::Map:
		{
			QVariantMap map;
			for (const auto &kv : v.map)
			{
				map.insert(QString::fromUtf8(kv.first.c_str()), naturalVariant(kv.second));
			}
			return QVariant(map);
		}
	}
	return QVariant();
}

// Resolves an enum/flag key, accepting "Key", "Scope::Key" and "A|B" for flags.
static bool enumFromString(const QMetaEnum &me, const std::string &text, int &out)
{
	bool ok = false;
	QByteArray key = QByteArray(text.c_str()).trimmed();

	out = me.isFlag() ? me.keysToValue(key.constData(), &ok) : me.keyToValue(key.constData(), &ok);

	if (!ok)
	{
		// Strip any scope qualifiers and retry, e.g. "Qt::AlignLeft|Qt::AlignTop".
		QList<QByteArray> parts = key.split('|');
		QByteArray stripped;
		for (QByteArray part : parts)
		{
			part = part.trimmed();
			const int scope = part.lastIndexOf("::");
			if (scope >= 0)
			{
				part = part.mid(scope + 2);
			}
			if (!stripped.isEmpty())
			{
				stripped.append('|');
			}
			stripped.append(part);
		}
		out = me.isFlag() ? me.keysToValue(stripped.constData(), &ok) : me.keyToValue(stripped.constData(), &ok);
	}
	return ok;
}

// Finds the QMetaEnum for a registered enum type, looking in the object's own
// meta object chain and then in the Qt namespace.
static QMetaEnum enumForType(int typeId, const QMetaObject *mo)
{
	QByteArray name = typeName(typeId);
	const int scope = name.lastIndexOf("::");
	QByteArray shortName = scope >= 0 ? name.mid(scope + 2) : name;
	// QFlags<Foo> or Foo
	if (shortName.startsWith("QFlags<"))
	{
		shortName = shortName.mid(7);
		shortName.chop(1);
		const int s2 = shortName.lastIndexOf("::");
		if (s2 >= 0) shortName = shortName.mid(s2 + 2);
	}
	for (const QMetaObject *m = mo; m != nullptr; m = m->superClass())
	{
		const int idx = m->indexOfEnumerator(shortName.constData());
		if (idx >= 0)
		{
			return m->enumerator(idx);
		}
	}
	const QMetaObject *qtNs = qtNamespaceMetaObject();
	const int idx = qtNs->indexOfEnumerator(shortName.constData());
	if (idx >= 0)
	{
		return qtNs->enumerator(idx);
	}
	return QMetaEnum();
}

static bool toVariant(const Value &v, int typeId, const QMetaEnum &me, const QMetaObject *mo,
	QVariant &out, std::string &err)
{
	if (typeId == QMetaType::UnknownType || typeId == QMetaType::QVariant)
	{
		out = naturalVariant(v);
		return true;
	}

	QMetaEnum menum = me;
	if (!menum.isValid() && typeIsEnum(typeId))
	{
		menum = enumForType(typeId, mo);
	}
	if (menum.isValid() || typeIsEnum(typeId))
	{
		int ival = 0;
		if (v.type == Value::Number)
		{
			ival = static_cast<int>(v.number);
		}
		else if (v.type == Value::String && menum.isValid())
		{
			if (!enumFromString(menum, v.string, ival))
			{
				err = "unknown value '" + v.string + "' for " + menum.scope() + "::" + menum.name();
				return false;
			}
		}
		else
		{
			err = std::string("expected enum name or number, got ") + valueTypeName(v);
			return false;
		}
		out = variantOfType(typeId, &ival);
		if (!out.isValid())
		{
			out = QVariant(ival);
		}
		return true;
	}

	switch (typeId)
	{
		case QMetaType::Bool:
			if (v.type == Value::Bool) out = QVariant(v.boolean);
			else if (v.type == Value::Number) out = QVariant(v.number != 0.0);
			else if (v.type == Value::Nil) out = QVariant(false);
			else if (v.type == Value::String)
			{
				const QString s = QString::fromUtf8(v.string.c_str()).toLower();
				out = QVariant(s == "true" || s == "1" || s == "yes" || s == "on");
			}
			else goto fail;
			return true;

		case QMetaType::QString:
			out = QVariant(toQString(v));
			return true;

		case QMetaType::QStringList:
			out = QVariant(toStringList(v));
			return true;

		case QMetaType::QSize:
		case QMetaType::QSizeF:
		{
			double w, h;
			if (!numberAt(v, 0, "width", w) || !numberAt(v, 1, "height", h)) goto fail;
			out = (typeId == QMetaType::QSize) ? QVariant(QSize(int(w), int(h))) : QVariant(QSizeF(w, h));
			return true;
		}
		case QMetaType::QPoint:
		case QMetaType::QPointF:
		{
			double x, y;
			if (!numberAt(v, 0, "x", x) || !numberAt(v, 1, "y", y)) goto fail;
			out = (typeId == QMetaType::QPoint) ? QVariant(QPoint(int(x), int(y))) : QVariant(QPointF(x, y));
			return true;
		}
		case QMetaType::QRect:
		case QMetaType::QRectF:
		{
			double x, y, w, h;
			if (!numberAt(v, 0, "x", x) || !numberAt(v, 1, "y", y) ||
				!numberAt(v, 2, "width", w) || !numberAt(v, 3, "height", h)) goto fail;
			out = (typeId == QMetaType::QRect) ? QVariant(QRect(int(x), int(y), int(w), int(h)))
			                                    : QVariant(QRectF(x, y, w, h));
			return true;
		}
		case QMetaType::QColor:
		{
			QColor c;
			if (v.type == Value::String)
			{
				c = QColor(QString::fromUtf8(v.string.c_str()));
			}
			else if (v.type == Value::Number)
			{
				c = QColor::fromRgb(static_cast<QRgb>(v.number) | 0xFF000000u);
			}
			else
			{
				double r, g, b, a = 255;
				if (!numberAt(v, 0, "r", r) || !numberAt(v, 1, "g", g) || !numberAt(v, 2, "b", b)) goto fail;
				numberAt(v, 3, "a", a);
				c = QColor(int(r), int(g), int(b), int(a));
			}
			if (!c.isValid())
			{
				err = "invalid color";
				return false;
			}
			out = QVariant(c);
			return true;
		}
		case QMetaType::QFont:
		{
			QFont f = QApplication::font();
			if (v.type == Value::String)
			{
				const QString s = QString::fromUtf8(v.string.c_str());
				if (s.contains(',')) f.fromString(s);
				else f.setFamily(s);
			}
			else if (v.type == Value::Map)
			{
				const Value *p;
				if ((p = v.find("family")) && p->isString()) f.setFamily(QString::fromUtf8(p->string.c_str()));
				if ((p = v.find("pointSize")) && p->isNumber()) f.setPointSizeF(p->number);
				if ((p = v.find("pixelSize")) && p->isNumber()) f.setPixelSize(int(p->number));
				if ((p = v.find("bold"))) f.setBold(p->type == Value::Bool ? p->boolean : p->number != 0);
				if ((p = v.find("italic"))) f.setItalic(p->type == Value::Bool ? p->boolean : p->number != 0);
				if ((p = v.find("underline"))) f.setUnderline(p->type == Value::Bool ? p->boolean : p->number != 0);
				if ((p = v.find("fixedPitch"))) f.setFixedPitch(p->type == Value::Bool ? p->boolean : p->number != 0);
			}
			else goto fail;
			out = QVariant(f);
			return true;
		}
		case QMetaType::QPixmap:
			if (v.type != Value::String) goto fail;
			out = QVariant(QPixmap(QString::fromUtf8(v.string.c_str())));
			return true;
		case QMetaType::QIcon:
			if (v.type != Value::String) goto fail;
			out = QVariant(QIcon(QString::fromUtf8(v.string.c_str())));
			return true;
		case QMetaType::QKeySequence:
			if (v.type != Value::String) goto fail;
			out = QVariant(QKeySequence(QString::fromUtf8(v.string.c_str())));
			return true;
		case QMetaType::QUrl:
			if (v.type != Value::String) goto fail;
			out = QVariant(QUrl(QString::fromUtf8(v.string.c_str())));
			return true;
		case QMetaType::QDate:
			if (v.type != Value::String) goto fail;
			out = QVariant(QDate::fromString(QString::fromUtf8(v.string.c_str()), Qt::ISODate));
			return true;
		case QMetaType::QTime:
			if (v.type != Value::String) goto fail;
			out = QVariant(QTime::fromString(QString::fromUtf8(v.string.c_str()), Qt::ISODate));
			return true;
		case QMetaType::QDateTime:
			if (v.type != Value::String) goto fail;
			out = QVariant(QDateTime::fromString(QString::fromUtf8(v.string.c_str()), Qt::ISODate));
			return true;
		default:
			break;
	}

	out = naturalVariant(v);
	if (out.userType() == typeId || convertVariant(out, typeId))
	{
		return true;
	}
fail:
	err = std::string("cannot convert ") + valueTypeName(v) + " to " + typeName(typeId);
	return false;
}

static Value fromVariant(const QVariant &v, const QMetaEnum &me = QMetaEnum());

static Value mapValue(std::initializer_list< std::pair<const char *, Value> > items)
{
	Value out = Value::newMap();
	for (const auto &kv : items)
	{
		out.map.emplace_back(kv.first, kv.second);
	}
	return out;
}

static Value fromVariant(const QVariant &v, const QMetaEnum &me)
{
	if (me.isValid())
	{
		const int ival = v.toInt();
		const QByteArray key = me.isFlag() ? me.valueToKeys(ival) : QByteArray(me.valueToKey(ival));
		if (!key.isEmpty())
		{
			return Value(key.toStdString());
		}
		return Value(ival);
	}

	switch (v.userType())
	{
		case QMetaType::UnknownType:
			return Value();
		case QMetaType::Bool:
			return Value(v.toBool());
		case QMetaType::Int:
		case QMetaType::UInt:
		case QMetaType::LongLong:
		case QMetaType::ULongLong:
		case QMetaType::Double:
		case QMetaType::Float:
		case QMetaType::Short:
		case QMetaType::UShort:
		case QMetaType::Char:
		case QMetaType::UChar:
		case QMetaType::SChar:
		case QMetaType::Long:
		case QMetaType::ULong:
			return Value(v.toDouble());
		case QMetaType::QString:
		case QMetaType::QByteArray:
		case QMetaType::QChar:
			return Value(v.toString().toStdString());
		case QMetaType::QStringList:
		{
			Value out = Value::newList();
			for (const QString &s : v.toStringList())
			{
				out.list.emplace_back(s.toStdString());
			}
			return out;
		}
		case QMetaType::QVariantList:
		{
			Value out = Value::newList();
			for (const QVariant &item : v.toList())
			{
				out.list.push_back(fromVariant(item));
			}
			return out;
		}
		case QMetaType::QVariantMap:
		case QMetaType::QVariantHash:
		{
			Value out = Value::newMap();
			const QVariantMap map = v.toMap();
			for (auto it = map.begin(); it != map.end(); ++it)
			{
				out.map.emplace_back(it.key().toStdString(), fromVariant(it.value()));
			}
			return out;
		}
		case QMetaType::QSize:
		{
			const QSize s = v.toSize();
			return mapValue({{"width", Value(s.width())}, {"height", Value(s.height())}});
		}
		case QMetaType::QSizeF:
		{
			const QSizeF s = v.toSizeF();
			return mapValue({{"width", Value(s.width())}, {"height", Value(s.height())}});
		}
		case QMetaType::QPoint:
		{
			const QPoint p = v.toPoint();
			return mapValue({{"x", Value(p.x())}, {"y", Value(p.y())}});
		}
		case QMetaType::QPointF:
		{
			const QPointF p = v.toPointF();
			return mapValue({{"x", Value(p.x())}, {"y", Value(p.y())}});
		}
		case QMetaType::QRect:
		{
			const QRect r = v.toRect();
			return mapValue({{"x", Value(r.x())}, {"y", Value(r.y())},
				{"width", Value(r.width())}, {"height", Value(r.height())}});
		}
		case QMetaType::QRectF:
		{
			const QRectF r = v.toRectF();
			return mapValue({{"x", Value(r.x())}, {"y", Value(r.y())},
				{"width", Value(r.width())}, {"height", Value(r.height())}});
		}
		case QMetaType::QColor:
		{
			const QColor c = v.value<QColor>();
			return Value(c.name(c.alpha() < 255 ? QColor::HexArgb : QColor::HexRgb).toStdString());
		}
		case QMetaType::QFont:
		{
			const QFont f = v.value<QFont>();
			return mapValue({{"family", Value(f.family().toStdString())},
				{"pointSize", Value(f.pointSizeF())}, {"pixelSize", Value(f.pixelSize())},
				{"bold", Value(f.bold())}, {"italic", Value(f.italic())},
				{"underline", Value(f.underline())}});
		}
		case QMetaType::QKeySequence:
			return Value(v.value<QKeySequence>().toString().toStdString());
		case QMetaType::QUrl:
			return Value(v.toUrl().toString().toStdString());
		case QMetaType::QDate:
			return Value(v.toDate().toString(Qt::ISODate).toStdString());
		case QMetaType::QTime:
			return Value(v.toTime().toString(Qt::ISODate).toStdString());
		case QMetaType::QDateTime:
			return Value(v.toDateTime().toString(Qt::ISODate).toStdString());
		case QMetaType::QModelIndex:
		{
			const QModelIndex idx = v.toModelIndex();
			return mapValue({{"row", Value(idx.row())}, {"column", Value(idx.column())},
				{"valid", Value(idx.isValid())}});
		}
		default:
			break;
	}
	if (typeIsEnum(v.userType()))
	{
		return Value(v.toInt());
	}
	if (v.canConvert<QString>())
	{
		return Value(v.toString().toStdString());
	}
	return Value();
}

//----------------------------------------------------
// Manager
//----------------------------------------------------
class Manager;
static Manager *mgr = nullptr;

class SignalRelay;

struct Entry
{
	QPointer<QObject> obj;
	int rootId = 0;
};

struct Root
{
	QPointer<QWidget> widget;
	SignalRelay *relay = nullptr;
};

// Receives arbitrary widget signals through dynamic slot ids and queues them
// as events for the Lua side. One relay per script-created top level widget.
class SignalRelay : public QObject
{
public:
	struct Conn
	{
		int widgetId;
		QMetaMethod method;
		int callbackRef;
	};

	SignalRelay(QObject *parent, unsigned generation)
		: QObject(parent), generation(generation) {}

	int addConnection(QObject *sender, const QMetaMethod &signal, int widgetId, int callbackRef)
	{
		const int slotId = static_cast<int>(conns.size());
		conns.push_back({widgetId, signal, callbackRef});
		const int slotIndex = QObject::staticMetaObject.methodCount() + slotId;
		if (!QMetaObject::connect(sender, signal.methodIndex(), this, slotIndex, Qt::DirectConnection))
		{
			conns.pop_back();
			return -1;
		}
		return slotId;
	}

	int qt_metacall(QMetaObject::Call call, int id, void **args) override
	{
		id = QObject::qt_metacall(call, id, args);
		if (id < 0)
		{
			return id;
		}
		if (call == QMetaObject::InvokeMetaMethod)
		{
			if (id < static_cast<int>(conns.size()))
			{
				deliver(conns[id], args);
			}
			return -1;
		}
		return id;
	}

private:
	void deliver(const Conn &c, void **args);

	std::vector<Conn> conns;
	unsigned generation;
};

class Manager : public QObject
{
public:
	Manager(void)
		: QObject(nullptr)
	{
		timer = new QTimer(this);
		timer->setInterval(20);
		connect(timer, &QTimer::timeout, this, &Manager::pollEvents);
	}

	// Runs fn on the GUI thread and waits for it.
	template <typename F>
	void gui(F &&fn)
	{
		if (onGuiThread())
		{
			fn();
		}
		else
		{
			QMetaObject::invokeMethod(this, std::forward<F>(fn), Qt::BlockingQueuedConnection);
		}
	}

	static bool onGuiThread(void)
	{
		return QThread::currentThread() == QCoreApplication::instance()->thread();
	}

	// ---- registry (GUI thread only) ----
	int registerObject(QObject *obj, int rootId)
	{
		auto it = idOf.find(obj);
		if (it != idOf.end())
		{
			auto e = entries.find(it->second);
			if (e != entries.end() && e->second.obj == obj)
			{
				return it->second;
			}
			idOf.erase(it);
		}
		const int id = nextId++;
		Entry entry;
		entry.obj = obj;
		entry.rootId = rootId ? rootId : id;
		entries[id] = entry;
		idOf[obj] = id;
		return id;
	}

	QObject *lookup(int id, std::string &err)
	{
		auto it = entries.find(id);
		if (it == entries.end() || it->second.obj.isNull())
		{
			err = "widget no longer exists";
			return nullptr;
		}
		return it->second.obj.data();
	}

	int rootOf(int id)
	{
		auto it = entries.find(id);
		return it == entries.end() ? 0 : it->second.rootId;
	}

	int addRoot(QWidget *w)
	{
		const int id = registerObject(w, 0);
		Root root;
		root.widget = w;
		root.relay = new SignalRelay(w, generation.load());
		roots[id] = root;
		if (!timer->isActive())
		{
			timer->start();
		}
		return id;
	}

	void destroyAllOnGui(void)
	{
		for (auto &kv : roots)
		{
			if (!kv.second.widget.isNull())
			{
				kv.second.widget->hide();
				kv.second.widget->deleteLater();
			}
		}
		roots.clear();
		entries.clear();
		idOf.clear();
		updateRegistered.store(false);
		timer->stop();
	}

	void destroyRoot(int rootId)
	{
		auto it = roots.find(rootId);
		if (it == roots.end())
		{
			return;
		}
		if (!it->second.widget.isNull())
		{
			it->second.widget->hide();
			it->second.widget->deleteLater();
		}
		roots.erase(it);
		for (auto e = entries.begin(); e != entries.end();)
		{
			if (e->second.rootId == rootId)
			{
				idOf.erase(e->second.obj.data());
				e = entries.erase(e);
			}
			else
			{
				++e;
			}
		}
		if (roots.empty() && !updateRegistered.load())
		{
			timer->stop();
		}
	}

	// ---- events (any thread) ----
	void pushEvent(Event &&ev, unsigned gen)
	{
		std::lock_guard<std::mutex> lock(eventMutex);
		if (gen != generation.load())
		{
			return;
		}
		events.push_back(std::move(ev));
		pending.store(static_cast<int>(events.size()));
	}

	std::vector<Event> takeEvents(void)
	{
		std::vector<Event> out;
		std::lock_guard<std::mutex> lock(eventMutex);
		out.assign(std::make_move_iterator(events.begin()), std::make_move_iterator(events.end()));
		events.clear();
		pending.store(0);
		return out;
	}

	void invalidateEvents(void)
	{
		std::lock_guard<std::mutex> lock(eventMutex);
		generation++;
		events.clear();
		pending.store(0);
	}

	void pollEvents(void)
	{
		if (pending.load() > 0 || updateRegistered.load())
		{
			FCEU_WRAPPER_SCOPED_LOCK();
			FCEU_LuaUiGuiTick();
		}
	}

	// Called on the GUI thread right after a signal was queued. Runs the
	// callback now unless Lua is busy, in which case the timer or the next
	// frame boundary delivers it.
	void dispatchNow(void)
	{
		FCEU_WRAPPER_SCOPED_LOCK();
		FCEU_LuaUiDispatchEvents();
	}

	void setUpdateRegistered(bool enabled)
	{
		updateRegistered.store(enabled);
		if (enabled && !timer->isActive())
		{
			QMetaObject::invokeMethod(timer, [this]() { timer->start(); }, Qt::QueuedConnection);
		}
	}

	std::map<int, Entry> entries;
	std::map<QObject *, int> idOf;
	std::map<int, Root> roots;
	int nextId = 1;

	std::mutex eventMutex;
	std::deque<Event> events;
	std::atomic<int> pending{0};
	std::atomic<unsigned> generation{1};
	std::atomic<bool> updateRegistered{false};
	QTimer *timer = nullptr;
};

void SignalRelay::deliver(const Conn &c, void **args)
{
	if (mgr == nullptr)
	{
		return;
	}
	Event ev;
	ev.callbackRef = c.callbackRef;
	ev.widgetId = c.widgetId;

	const int n = c.method.parameterCount();
	const QList<QByteArray> typeNames = c.method.parameterTypes();
	for (int i = 0; i < n; i++)
	{
		const int typeId = c.method.parameterType(i);
		const QByteArray &tn = typeNames.value(i);
		void *ptr = args[i + 1];

		if (tn == "QListWidgetItem*")
		{
			QListWidgetItem *item = *reinterpret_cast<QListWidgetItem **>(ptr);
			ev.args.push_back(item ? Value(item->text().toStdString()) : Value());
		}
		else if (tn == "QTableWidgetItem*")
		{
			QTableWidgetItem *item = *reinterpret_cast<QTableWidgetItem **>(ptr);
			ev.args.push_back(item ? mapValue({{"row", Value(item->row())}, {"column", Value(item->column())},
				{"text", Value(item->text().toStdString())}}) : Value());
		}
		else if (tn == "QTreeWidgetItem*")
		{
			QTreeWidgetItem *item = *reinterpret_cast<QTreeWidgetItem **>(ptr);
			ev.args.push_back(item ? Value(item->text(0).toStdString()) : Value());
		}
		else if (typeId == QMetaType::UnknownType || tn.endsWith('*'))
		{
			ev.args.push_back(Value());
		}
		else
		{
			ev.args.push_back(fromVariant(variantOfType(typeId, ptr)));
		}
	}
	mgr->pushEvent(std::move(ev), generation);

	if (Manager::onGuiThread())
	{
		mgr->dispatchNow();
	}
}

//----------------------------------------------------
// Widget class aliases
//----------------------------------------------------
static const std::map<std::string, const char *> &widgetAliases()
{
	static const std::map<std::string, const char *> aliases = {
		{"button", "QPushButton"}, {"pushbutton", "QPushButton"},
		{"toolbutton", "QToolButton"}, {"commandlink", "QCommandLinkButton"},
		{"label", "QLabel"}, {"checkbox", "QCheckBox"}, {"check", "QCheckBox"},
		{"radio", "QRadioButton"}, {"radiobutton", "QRadioButton"},
		{"lineedit", "QLineEdit"}, {"edit", "QLineEdit"}, {"input", "QLineEdit"},
		{"textedit", "QTextEdit"}, {"plaintextedit", "QPlainTextEdit"}, {"textbrowser", "QTextBrowser"},
		{"spinbox", "QSpinBox"}, {"spin", "QSpinBox"}, {"doublespinbox", "QDoubleSpinBox"},
		{"slider", "QSlider"}, {"dial", "QDial"}, {"scrollbar", "QScrollBar"},
		{"combobox", "QComboBox"}, {"combo", "QComboBox"}, {"dropdown", "QComboBox"},
		{"fontcombobox", "QFontComboBox"},
		{"listwidget", "QListWidget"}, {"list", "QListWidget"},
		{"tablewidget", "QTableWidget"}, {"table", "QTableWidget"},
		{"treewidget", "QTreeWidget"}, {"tree", "QTreeWidget"},
		{"groupbox", "QGroupBox"}, {"group", "QGroupBox"},
		{"tabwidget", "QTabWidget"}, {"tabs", "QTabWidget"}, {"tab", "QWidget"},
		{"progressbar", "QProgressBar"}, {"progress", "QProgressBar"},
		{"lcd", "QLCDNumber"}, {"lcdnumber", "QLCDNumber"},
		{"widget", "QWidget"}, {"panel", "QWidget"}, {"page", "QWidget"},
		{"frame", "QFrame"}, {"scrollarea", "QScrollArea"}, {"splitter", "QSplitter"},
		{"stackedwidget", "QStackedWidget"}, {"stack", "QStackedWidget"}, {"toolbox", "QToolBox"},
		{"dialog", "QDialog"}, {"window", "QWidget"},
		{"dateedit", "QDateEdit"}, {"timeedit", "QTimeEdit"}, {"datetimeedit", "QDateTimeEdit"},
		{"calendar", "QCalendarWidget"}, {"keysequenceedit", "QKeySequenceEdit"},
		{"line", "QFrame"},
	};
	return aliases;
}

static QString widgetClassFor(const std::string &name)
{
	const auto &aliases = widgetAliases();
	std::string lower = name;
	std::transform(lower.begin(), lower.end(), lower.begin(), ::tolower);
	auto it = aliases.find(lower);
	if (it != aliases.end())
	{
		return it->second;
	}
	return QString::fromStdString(name);
}

static const std::map<std::string, const char *> &layoutAliases()
{
	static const std::map<std::string, const char *> aliases = {
		{"vbox", "QVBoxLayout"}, {"vertical", "QVBoxLayout"}, {"v", "QVBoxLayout"},
		{"hbox", "QHBoxLayout"}, {"horizontal", "QHBoxLayout"}, {"h", "QHBoxLayout"},
		{"grid", "QGridLayout"}, {"form", "QFormLayout"},
		{"qvboxlayout", "QVBoxLayout"}, {"qhboxlayout", "QHBoxLayout"},
		{"qgridlayout", "QGridLayout"}, {"qformlayout", "QFormLayout"},
	};
	return aliases;
}

static QString layoutClassFor(const std::string &name, bool &ok)
{
	const auto &aliases = layoutAliases();
	std::string lower = name;
	std::transform(lower.begin(), lower.end(), lower.begin(), ::tolower);
	auto it = aliases.find(lower);
	ok = it != aliases.end();
	return ok ? QString(it->second) : QString();
}

//----------------------------------------------------
// Property access
//----------------------------------------------------
static bool boolOf(const Value &v)
{
	return v.type == Value::Bool ? v.boolean : (v.type == Value::Number ? v.number != 0 : !v.isNil());
}

// Convenience pseudo properties for item widgets that have no Q_PROPERTY API.
static bool extraProperty(QObject *obj, const std::string &name, bool write, Value &val, bool &handled, std::string &err)
{
	handled = false;

	if (name == "items")
	{
		if (auto *cb = qobject_cast<QComboBox *>(obj))
		{
			handled = true;
			if (write)
			{
				cb->clear();
				cb->addItems(toStringList(val));
			}
			else
			{
				val = Value::newList();
				for (int i = 0; i < cb->count(); i++) val.list.emplace_back(cb->itemText(i).toStdString());
			}
			return true;
		}
		if (auto *lw = qobject_cast<QListWidget *>(obj))
		{
			handled = true;
			if (write)
			{
				lw->clear();
				lw->addItems(toStringList(val));
			}
			else
			{
				val = Value::newList();
				for (int i = 0; i < lw->count(); i++) val.list.emplace_back(lw->item(i)->text().toStdString());
			}
			return true;
		}
	}
	else if (name == "horizontalHeaderLabels" || name == "verticalHeaderLabels")
	{
		if (auto *tw = qobject_cast<QTableWidget *>(obj))
		{
			handled = true;
			if (!write)
			{
				err = name + " is write only";
				return false;
			}
			if (name[0] == 'h') tw->setHorizontalHeaderLabels(toStringList(val));
			else tw->setVerticalHeaderLabels(toStringList(val));
			return true;
		}
		if (auto *tw = qobject_cast<QTreeWidget *>(obj))
		{
			handled = true;
			if (!write || name[0] != 'h')
			{
				err = name + " is not supported on QTreeWidget";
				return false;
			}
			tw->setHeaderLabels(toStringList(val));
			return true;
		}
	}
	else if (name == "selectedItems")
	{
		if (auto *lw = qobject_cast<QListWidget *>(obj))
		{
			handled = true;
			if (write) { err = "selectedItems is read only"; return false; }
			val = Value::newList();
			for (QListWidgetItem *item : lw->selectedItems()) val.list.emplace_back(item->text().toStdString());
			return true;
		}
	}
	else if (name == "currentText")
	{
		if (auto *lw = qobject_cast<QListWidget *>(obj))
		{
			handled = true;
			if (write) { err = "currentText is read only"; return false; }
			val = lw->currentItem() ? Value(lw->currentItem()->text().toStdString()) : Value();
			return true;
		}
	}
	return true;
}

static QMetaProperty findProperty(QObject *obj, const std::string &name)
{
	const QMetaObject *mo = obj->metaObject();
	int idx = mo->indexOfProperty(name.c_str());

	if (idx < 0 && name == "title")
	{
		idx = mo->indexOfProperty("windowTitle");
	}
	else if (idx < 0 && name == "tooltip")
	{
		idx = mo->indexOfProperty("toolTip");
	}
	return idx >= 0 ? mo->property(idx) : QMetaProperty();
}

static bool setPropertyOnGui(QObject *obj, const std::string &name, const Value &v, std::string &err)
{
	bool handled = false;
	Value tmp = v;
	if (!extraProperty(obj, name, true, tmp, handled, err))
	{
		return false;
	}
	if (handled)
	{
		return true;
	}
	QMetaProperty mp = findProperty(obj, name);
	if (!mp.isValid())
	{
		err = std::string(obj->metaObject()->className()) + " has no property '" + name + "'";
		return false;
	}
	if (!mp.isWritable())
	{
		err = "property '" + name + "' is read only";
		return false;
	}
	QVariant var;
	QMetaEnum me = (mp.isEnumType() || mp.isFlagType()) ? mp.enumerator() : QMetaEnum();
	if (!toVariant(v, mp.userType(), me, obj->metaObject(), var, err))
	{
		err = "property '" + name + "': " + err;
		return false;
	}
	if (!mp.write(obj, var))
	{
		err = "failed to set property '" + name + "'";
		return false;
	}
	return true;
}

static bool getPropertyOnGui(QObject *obj, const std::string &name, Value &out, std::string &err)
{
	bool handled = false;
	if (!extraProperty(obj, name, false, out, handled, err))
	{
		return false;
	}
	if (handled)
	{
		return true;
	}
	QMetaProperty mp = findProperty(obj, name);
	if (!mp.isValid())
	{
		err = std::string(obj->metaObject()->className()) + " has no property '" + name + "'";
		return false;
	}
	QMetaEnum me = (mp.isEnumType() || mp.isFlagType()) ? mp.enumerator() : QMetaEnum();
	out = fromVariant(mp.read(obj), me);
	return true;
}

//----------------------------------------------------
// Method invocation
//----------------------------------------------------
static bool numArg(const std::vector<Value> &args, size_t i, int &out)
{
	if (i >= args.size() || args[i].type != Value::Number) return false;
	out = static_cast<int>(args[i].number);
	return true;
}

// Methods that are neither slots nor invokable, for the common item widgets.
static bool extraMethod(QObject *obj, const std::string &name, const std::vector<Value> &args,
	Value &ret, bool &handled, std::string &err)
{
	handled = true;
	int i = 0, j = 0;

	if (auto *cb = qobject_cast<QComboBox *>(obj))
	{
		if (name == "addItem" && args.size() == 1) { cb->addItem(toQString(args[0])); return true; }
		if (name == "addItems" && args.size() == 1) { cb->addItems(toStringList(args[0])); return true; }
		if (name == "insertItem" && args.size() == 2 && numArg(args, 0, i)) { cb->insertItem(i, toQString(args[1])); return true; }
		if (name == "removeItem" && numArg(args, 0, i)) { cb->removeItem(i); return true; }
		if (name == "setItemText" && args.size() == 2 && numArg(args, 0, i)) { cb->setItemText(i, toQString(args[1])); return true; }
		if (name == "itemText" && numArg(args, 0, i)) { ret = Value(cb->itemText(i).toStdString()); return true; }
		if (name == "findText" && args.size() == 1) { ret = Value(cb->findText(toQString(args[0]))); return true; }
	}
	else if (auto *lw = qobject_cast<QListWidget *>(obj))
	{
		if (name == "addItem" && args.size() == 1) { lw->addItem(toQString(args[0])); return true; }
		if (name == "addItems" && args.size() == 1) { lw->addItems(toStringList(args[0])); return true; }
		if (name == "insertItem" && args.size() == 2 && numArg(args, 0, i)) { lw->insertItem(i, toQString(args[1])); return true; }
		if ((name == "removeItem" || name == "takeItem") && numArg(args, 0, i)) { delete lw->takeItem(i); return true; }
		if (name == "setItemText" && args.size() == 2 && numArg(args, 0, i))
		{
			if (lw->item(i)) lw->item(i)->setText(toQString(args[1]));
			return true;
		}
		if (name == "itemText" && numArg(args, 0, i))
		{
			ret = lw->item(i) ? Value(lw->item(i)->text().toStdString()) : Value();
			return true;
		}
	}
	else if (auto *tw = qobject_cast<QTableWidget *>(obj))
	{
		if (name == "setItem" && args.size() == 3 && numArg(args, 0, i) && numArg(args, 1, j))
		{
			QTableWidgetItem *item = tw->item(i, j);
			if (item == nullptr)
			{
				item = new QTableWidgetItem();
				tw->setItem(i, j, item);
			}
			item->setText(toQString(args[2]));
			return true;
		}
		if ((name == "item" || name == "itemText") && numArg(args, 0, i) && numArg(args, 1, j))
		{
			ret = tw->item(i, j) ? Value(tw->item(i, j)->text().toStdString()) : Value();
			return true;
		}
		if (name == "setHorizontalHeaderLabels" && args.size() == 1) { tw->setHorizontalHeaderLabels(toStringList(args[0])); return true; }
		if (name == "setVerticalHeaderLabels" && args.size() == 1) { tw->setVerticalHeaderLabels(toStringList(args[0])); return true; }
	}
	else if (auto *tabs = qobject_cast<QTabWidget *>(obj))
	{
		if (name == "setTabText" && args.size() == 2 && numArg(args, 0, i)) { tabs->setTabText(i, toQString(args[1])); return true; }
		if (name == "tabText" && numArg(args, 0, i)) { ret = Value(tabs->tabText(i).toStdString()); return true; }
		if (name == "setTabEnabled" && args.size() == 2 && numArg(args, 0, i)) { tabs->setTabEnabled(i, boolOf(args[1])); return true; }
	}
	else if (auto *sp = qobject_cast<QSplitter *>(obj))
	{
		if (name == "setSizes" && args.size() == 1)
		{
			QList<int> sizes;
			for (const Value &v : args[0].list) sizes.append(static_cast<int>(v.number));
			sp->setSizes(sizes);
			return true;
		}
		if (name == "sizes")
		{
			ret = Value::newList();
			for (int s : sp->sizes()) ret.list.emplace_back(s);
			return true;
		}
	}
	if (auto *sb = qobject_cast<QSpinBox *>(obj))
	{
		if (name == "setRange" && args.size() == 2 && numArg(args, 0, i) && numArg(args, 1, j)) { sb->setRange(i, j); return true; }
	}
	else if (auto *dsb = qobject_cast<QDoubleSpinBox *>(obj))
	{
		if (name == "setRange" && args.size() == 2 && args[0].isNumber() && args[1].isNumber())
		{
			dsb->setRange(args[0].number, args[1].number);
			return true;
		}
	}
	if (auto *w = qobject_cast<QWidget *>(obj))
	{
		if (name == "resize" && args.size() == 2 && numArg(args, 0, i) && numArg(args, 1, j)) { w->resize(i, j); return true; }
		if (name == "move" && args.size() == 2 && numArg(args, 0, i) && numArg(args, 1, j)) { w->move(i, j); return true; }
		if (name == "setFixedSize" && args.size() == 2 && numArg(args, 0, i) && numArg(args, 1, j)) { w->setFixedSize(i, j); return true; }
		if (name == "adjustSize" && args.empty()) { w->adjustSize(); return true; }
		if (name == "activateWindow" && args.empty()) { w->activateWindow(); return true; }
	}
	handled = false;
	return true;
}

static bool callMethodOnGui(QObject *obj, const std::string &name, const std::vector<Value> &args,
	Value &ret, std::string &err)
{
	const QMetaObject *mo = obj->metaObject();
	const int argc = static_cast<int>(args.size());
	QMetaMethod method;
	std::string convErr;

	// Pick the first slot/invokable with this name and argument count whose
	// parameters accept the given values.
	std::vector<QVariant> store;
	for (int i = 0; i < mo->methodCount(); i++)
	{
		const QMetaMethod m = mo->method(i);
		if (m.name() != QByteArray(name.c_str()) || m.parameterCount() != argc)
		{
			continue;
		}
		if (m.methodType() != QMetaMethod::Slot && m.methodType() != QMetaMethod::Method &&
			m.methodType() != QMetaMethod::Signal)
		{
			continue;
		}
		std::vector<QVariant> candidate(argc);
		bool ok = true;
		for (int a = 0; a < argc && ok; a++)
		{
			ok = toVariant(args[a], m.parameterType(a), QMetaEnum(), mo, candidate[a], convErr);
		}
		if (ok)
		{
			method = m;
			store.swap(candidate);
			break;
		}
	}

	if (!method.isValid())
	{
		bool handled = false;
		if (!extraMethod(obj, name, args, ret, handled, err))
		{
			return false;
		}
		if (handled)
		{
			return true;
		}
		if (!convErr.empty())
		{
			err = "method '" + name + "': " + convErr;
		}
		else
		{
			err = std::string(mo->className()) + " has no invokable method '" + name + "' taking " +
				std::to_string(argc) + " argument(s)";
		}
		return false;
	}

	if (argc > 10)
	{
		err = "too many arguments";
		return false;
	}

	const QList<QByteArray> paramNames = method.parameterTypes();
	QGenericArgument gargs[10];
	for (int a = 0; a < argc; a++)
	{
		gargs[a] = QGenericArgument(paramNames.at(a).constData(), store[a].constData());
	}

	const int retType = method.returnType();
	QVariant retVar;
	QGenericReturnArgument retArg;
	if (retType != QMetaType::Void && retType != QMetaType::UnknownType)
	{
		retVar = variantOfType(retType, nullptr);
		retArg = QGenericReturnArgument(method.typeName(), retVar.data());
	}

	const bool ok = method.invoke(obj, Qt::DirectConnection, retArg,
		gargs[0], gargs[1], gargs[2], gargs[3], gargs[4],
		gargs[5], gargs[6], gargs[7], gargs[8], gargs[9]);

	if (!ok)
	{
		err = "invoke of '" + name + "' failed";
		return false;
	}
	if (retVar.isValid())
	{
		ret = fromVariant(retVar, typeIsEnum(retType) ? enumForType(retType, mo) : QMetaEnum());
	}
	return true;
}

static QMetaMethod findSignal(QObject *obj, const std::string &name)
{
	const QMetaObject *mo = obj->metaObject();
	const QByteArray wanted(name.c_str());

	if (wanted.contains('('))
	{
		const int idx = mo->indexOfSignal(QMetaObject::normalizedSignature(wanted.constData()));
		return idx >= 0 ? mo->method(idx) : QMetaMethod();
	}
	for (int i = 0; i < mo->methodCount(); i++)
	{
		const QMetaMethod m = mo->method(i);
		if (m.methodType() == QMetaMethod::Signal && m.name() == wanted)
		{
			return m;
		}
	}
	return QMetaMethod();
}

//----------------------------------------------------
// Lua UI reference
//----------------------------------------------------
namespace
{
	class ReferenceDialog : public QDialog
	{
		Q_DECLARE_TR_FUNCTIONS(LuaUiReference)

	public:
		explicit ReferenceDialog(QWidget *parent);

	private:
		struct Member
		{
			QString name, details;
		};
		struct Group
		{
			QString title;
			QList<Member> members;
		};
		struct Widget
		{
			QString className, example;
			QStringList aliases;
			QList<Group> groups;
			bool inspected = false;

			bool matchesName(const QString &query) const
			{
				return className.contains(query, Qt::CaseInsensitive) ||
					aliases.join(' ').contains(query, Qt::CaseInsensitive);
			}
		};

		static QString code(const QString &text)
		{
			return "<code>" + text.toHtmlEscaped() + "</code>";
		}

		static QString highlightedCode(const QString &text, const QTextBrowser *browser)
		{
			const bool dark = browser->palette().color(QPalette::Base).lightness() < 128;
			QTextDocument document(text);
			LuaSyntaxHighlighter highlighter(&document);
			highlighter.setTheme(dark ? LuaSyntaxTheme::dark() : LuaSyntaxTheme::light());

			QString html = "<pre>";
			for (auto block = document.begin(); block.isValid(); block = block.next())
			{
				const QString line = block.text();
				int end = 0;
				const auto formats = block.layout()->formats();
				for (const auto &range : formats)
				{
					html += line.mid(end, range.start - end).toHtmlEscaped();
					html += "<span style=\"color:" + range.format.foreground().color().name();
					if (range.format.fontWeight() == QFont::Bold) html += ";font-weight:bold";
					if (range.format.fontItalic()) html += ";font-style:italic";
					html += "\">" + line.mid(range.start, range.length).toHtmlEscaped() + "</span>";
					end = range.start + range.length;
				}
				html += line.mid(end).toHtmlEscaped();
				if (block.next().isValid()) html += '\n';
			}
			return html + "</pre>";
		}

		static QTextBrowser *page(QTabWidget *tabs, const QString &title, const QString &html)
		{
			auto *browser = new QTextBrowser(tabs);
			browser->setHtml(html);
			tabs->addTab(browser, title);
			return browser;
		}

		static QString script(const QString &body)
		{
			return "local dlg = ui.dialog{\n  title = \"Lua UI example\", layout = \"vbox\",\n" +
				body + "\n}\ndlg:show()\n\nwhile true do\n  emu.frameadvance()\nend\n";
		}

#ifdef __QT_UI_TOOLS__
		void inspect(Widget &entry);
		void filter();
		void showWidget(int index);

		QUiLoader loader;
		QList<Widget> catalog;
		QComboBox *scope = nullptr;
		QLineEdit *search = nullptr;
		QListWidget *results = nullptr;
		QTextBrowser *details = nullptr;
		QPushButton *copy = nullptr;
		QString currentExample;
#endif
	};

	ReferenceDialog::ReferenceDialog(QWidget *parent) : QDialog(parent)
	{
		setObjectName("luaUiReference");
		setWindowTitle(tr("Lua UI Reference"));
		resize(850, 640);

		auto *layout = new QVBoxLayout(this);
		auto *tabs = new QTabWidget(this);
		layout->addWidget(tabs);

		const QString quickStart = script(
			"  { class = \"button\", name = \"button\", text = \"Click me\",\n"
			"    on = { [\"clicked(bool)\"] = function(w, checked)\n"
			"      print(w.text)\n"
			"      w.text = \"Clicked\"\n"
			"    end } },");
		auto *quickStartPage = page(tabs, tr("Quick Start"), QString());
		quickStartPage->setHtml(
			tr("<h2>Build your first window</h2>"
				"<p>Save this as a Lua script and run it in FCEUX. <code>ui.dialog</code> builds a hidden window; "
				"<code>dlg:show()</code> displays it. The frame loop keeps the script and its window alive. "
				"Stop the script to close the window.</p>"
				"<p>Clicking the button runs the callback. Its first argument is the widget handle; "
				"the remaining arguments come from the signal. Read and write properties through the handle, "
				"as with <code>w.text</code> below.</p>") +
			highlightedCode(quickStart, quickStartPage) +
			tr("<p>Use the Widgets tab to find other classes, properties and signals. "
				"The bundled <code>UiDialogExample.lua</code> demonstrates tabs, grids, lists and tables.</p>"));

		auto *widgetPage = new QWidget(tabs);
		auto *widgetLayout = new QVBoxLayout(widgetPage);
		tabs->addTab(widgetPage, tr("Widgets"));

#ifdef __QT_UI_TOOLS__
		const std::map<QString, QString> examples = {
			{"QCheckBox", "  { class = \"checkbox\", text = \"Freeze\", checked = false,\n"
				"    on = { [\"toggled(bool)\"] = function(w, checked) print(checked) end } },"},
			{"QComboBox", "  { class = \"combobox\", items = { \"Easy\", \"Hard\" }, currentIndex = 0,\n"
				"    on = { [\"currentIndexChanged(int)\"] = function(w, i) print(i, w.currentText) end } },"},
			{"QLabel", "  { class = \"label\", text = \"Ready\", alignment = \"AlignCenter\" },"},
			{"QLineEdit", "  { class = \"lineedit\", placeholderText = \"Enter a name\",\n"
				"    on = { [\"editingFinished()\"] = function(w) print(w.text) end } },"},
			{"QListWidget", "  { class = \"listwidget\", items = { \"Mario\", \"Luigi\" },\n"
				"    on = { [\"currentTextChanged(QString)\"] = function(w, text) print(text) end } },"},
			{"QProgressBar", "  { class = \"progressbar\", minimum = 0, maximum = 100, value = 40 },"},
			{"QPushButton", "  { class = \"button\", text = \"Click me\",\n"
				"    on = { [\"clicked(bool)\"] = function(w, checked) print(w.text) end } },"},
			{"QSlider", "  { class = \"slider\", orientation = \"Horizontal\", minimum = 0, maximum = 100,\n"
				"    on = { [\"valueChanged(int)\"] = function(w, value) print(value) end } },"},
			{"QSpinBox", "  { class = \"spinbox\", minimum = 0, maximum = 255, value = 32,\n"
				"    on = { [\"valueChanged(int)\"] = function(w, value) print(value) end } },"},
			{"QTabWidget", "  { class = \"tabs\",\n"
				"    { class = \"page\", tab = \"Status\", { class = \"label\", text = \"Ready\" } },\n"
				"    { class = \"page\", tab = \"Options\", { class = \"checkbox\", text = \"Enabled\" } },\n"
				"  },"},
		};

		QStringList classes;
		for (const auto &name : loader.availableWidgets())
		{
			classes.append(widgetClassFor(name.toStdString()));
		}
		classes.removeDuplicates();
		classes.sort(Qt::CaseInsensitive);
		for (const auto &name : classes)
		{
			Widget entry;
			entry.className = name;
			for (const auto &alias : widgetAliases())
			{
				if (name == QLatin1String(alias.second))
				{
					entry.aliases.append(QString::fromStdString(alias.first));
				}
			}
			const auto example = examples.find(name);
			if (example != examples.end())
			{
				entry.example = script(example->second);
			}
			catalog.append(std::move(entry));
		}

		auto *filters = new QHBoxLayout();
		scope = new QComboBox(widgetPage);
		scope->addItem(tr("Common Widgets"));
		scope->addItem(tr("All Widgets"));
		scope->setAccessibleName(tr("Widget scope"));
		filters->addWidget(scope);
		search = new QLineEdit(widgetPage);
		search->setPlaceholderText(tr("Search by alias, class, property, or signal"));
		search->setAccessibleName(tr("Search widgets"));
		search->setClearButtonEnabled(true);
		filters->addWidget(search, 1);
		widgetLayout->addLayout(filters);

		auto *splitter = new QSplitter(widgetPage);
		results = new QListWidget(splitter);
		results->setAccessibleName(tr("Matching widgets"));
		details = new QTextBrowser(splitter);
		details->setAccessibleName(tr("Widget reference"));
		splitter->setStretchFactor(1, 1);
		splitter->setSizes({240, 570});
		widgetLayout->addWidget(splitter);
		copy = new QPushButton(tr("Copy Lua Example"), widgetPage);
		widgetLayout->addWidget(copy, 0, Qt::AlignRight);

		connect(scope, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this]() { filter(); });
		connect(search, &QLineEdit::textChanged, this, [this]() { filter(); });
		connect(results, &QListWidget::currentItemChanged, this, [this](QListWidgetItem *item)
		{
			showWidget(item ? item->data(Qt::UserRole).toInt() : -1);
		});
		connect(copy, &QPushButton::clicked, this, [this]()
		{
			QApplication::clipboard()->setText(currentExample);
		});
		filter();
#else
		auto *unavailable = new QLabel(tr("The widget catalog and script-created UI require Qt UiTools. "
			"This build of FCEUX was compiled without it."), widgetPage);
		unavailable->setWordWrap(true);
		widgetLayout->addWidget(unavailable);
		widgetLayout->addStretch();
#endif

		QString layouts = tr("<h2>Layouts and spec keys</h2>"
			"<p>A spec is a Lua table. Array entries are child specs, in order. A widget with children "
			"usually gets a vertical layout when none is specified. Containers such as <code>tabs</code> "
			"and <code>scrollarea</code> accept children directly. Use a table with <code>layout</code> "
			"but no <code>class</code> for a nested layout.</p>"
			"<ul><li><code>vbox</code> / <code>hbox</code>: stack children vertically / horizontally.</li>"
			"<li><code>grid</code>: place children with zero-based <code>row</code> and <code>col</code> "
			"(<code>column</code>), and optional <code>rowspan</code> / <code>colspan</code>. "
			"Without a position, placement follows array order using <code>columns</code> (default 2).</li>"
			"<li><code>form</code>: one child per row, with an optional <code>label</code>.</li></ul>"
			"<h3>Common keys</h3><ul>"
			"<li><code>class</code>: widget alias or Qt class. The root defaults to <code>QDialog</code>.</li>"
			"<li><code>name</code>: object name; find the child as <code>dlg.name</code>.</li>"
			"<li><code>layout</code>: layout to use for this widget's children.</li>"
			"<li><code>on</code>: map of signal names or signatures to Lua callback functions.</li>"
			"<li><code>tab</code>: page title in tabs or a toolbox; defaults to <code>title</code>, then <code>name</code>.</li>"
			"<li><code>stretch</code>: stretch factor in box layouts. <code>align</code>: placement flags such as "
			"<code>\"AlignRight|AlignTop\"</code>; distinct from a widget's <code>alignment</code> property.</li>"
			"<li><code>{ stretch = 1 }</code>: add stretch in a box layout. "
			"<code>{ spacer = \"horizontal\" }</code> or <code>\"vertical\"</code>: expanding grid spacer.</li>"
			"<li>Other named keys set widget or layout properties. For example, <code>title</code> is an alias "
			"for <code>windowTitle</code>.</li></ul><h3>Layout names and aliases</h3><ul>");
		for (const auto &name : { "QVBoxLayout", "QHBoxLayout", "QGridLayout", "QFormLayout" })
		{
			QStringList aliases;
			for (const auto &alias : layoutAliases())
			{
				if (std::strcmp(name, alias.second) == 0)
				{
					aliases.append(code(QString::fromStdString(alias.first)));
				}
			}
			layouts += "<li>" + code(QLatin1String(name)) + ": " + aliases.join(", ") + "</li>";
		}
		page(tabs, tr("Layouts and Specs"), layouts + "</ul>");
		page(tabs, tr("Widget Handles"),
			tr("<h2>Widget handles</h2>"
				"<p><code>ui.dialog(spec)</code> and <code>ui.load(path)</code> return a handle. "
				"A field lookup checks handle methods, then named children, then widget properties. "
				"Use <code>:widget(name)</code> or <code>:get(property)</code> to avoid name conflicts.</p>"
				"<ul><li><code>h:show()</code>, <code>h:hide()</code>, <code>h:close()</code>, "
				"<code>h:raise()</code>: control visibility and stacking. Closing a script window leaves its handle valid.</li>"
				"<li><code>h:exec()</code>: run a dialog modally and return its result code.</li>"
				"<li><code>h:get(property)</code>, <code>h:set(property, value)</code>: read or write a property.</li>"
				"<li><code>h:widget(name)</code> (alias <code>child</code>): find a named descendant or return <code>nil</code>.</li>"
				"<li><code>h:on(signal, fn)</code> (alias <code>onsignal</code>): connect a callback. "
				"Use the full signature, such as <code>\"valueChanged(int)\"</code>, to select an overload. "
				"Callbacks cannot call <code>emu.frameadvance()</code>.</li>"
				"<li><code>h:call(method, ...)</code>: invoke a Qt slot or invokable method by name.</li>"
				"<li><code>h:adjustsize()</code>: resize to the layout's preferred size.</li>"
				"<li><code>h:valid()</code>, <code>h:name()</code>, <code>h:class()</code>: check whether the "
				"widget still exists, or get its object name or class.</li>"
				"<li><code>h:destroy()</code>: delete the widget and invalidate its handle.</li></ul>"
				"<h3>Property values</h3>"
				"<p>Use Lua booleans, numbers and strings for simple Qt types. Enums accept names such as "
				"<code>\"Horizontal\"</code> or numbers; combine flag names with <code>|</code>. "
				"Lists use tables, and sizes, points and rectangles use named fields such as "
				"<code>width</code>, <code>height</code>, <code>x</code> and <code>y</code>. "
				"Not every Qt type can be converted to or from Lua.</p>"));

		auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
		auto *copyQuickStart = buttons->addButton(tr("Copy Quick Start"), QDialogButtonBox::ActionRole);
		connect(copyQuickStart, &QPushButton::clicked, this, [quickStart]()
		{
			QApplication::clipboard()->setText(quickStart);
		});
		connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::close);
		layout->addWidget(buttons);
	}

#ifdef __QT_UI_TOOLS__
	void ReferenceDialog::inspect(Widget &entry)
	{
		if (entry.inspected) return;
		entry.inspected = true;

		QScopedPointer<QWidget> widget(loader.createWidget(entry.className));
		if (!widget) return;

		const QMetaObject *meta = widget->metaObject();
		// Qt Designer can return an internal subclass of the requested widget.
		for (const QMetaObject *base = meta; base; base = base->superClass())
		{
			if (entry.className == QLatin1String(base->className()))
			{
				meta = base;
				break;
			}
		}

		Group extras{tr("Lua property shortcuts"), {}};
		const auto addExtra = [&extras](const char *name, const QString &description)
		{
			extras.members.append(Member{QLatin1String(name), description.toHtmlEscaped()});
		};
		if (meta->indexOfProperty("title") < 0)
			addExtra("title", tr("Alias for windowTitle."));
		if (meta->indexOfProperty("tooltip") < 0)
			addExtra("tooltip", tr("Alias for toolTip."));
		if (qobject_cast<QComboBox *>(widget.data()) || qobject_cast<QListWidget *>(widget.data()))
			addExtra("items", tr("Read/write Lua array of strings. Setting it replaces the items."));
		if (qobject_cast<QListWidget *>(widget.data()))
		{
			addExtra("currentText", tr("Read-only string, or nil if there is no current item."));
			addExtra("selectedItems", tr("Read-only Lua array of selected item texts."));
		}
		if (qobject_cast<QTableWidget *>(widget.data()) || qobject_cast<QTreeWidget *>(widget.data()))
			addExtra("horizontalHeaderLabels", tr("Write-only Lua array of strings."));
		if (qobject_cast<QTableWidget *>(widget.data()))
			addExtra("verticalHeaderLabels", tr("Write-only Lua array of strings."));
		entry.groups.append(std::move(extras));

		Group properties{tr("Properties"), {}}, inheritedProperties{tr("Inherited properties"), {}};
		for (int i = 0; i < meta->propertyCount(); ++i)
		{
			const auto property = meta->property(i);
			if (meta->indexOfProperty(property.name()) != i) continue;
			const int type = property.userType();
			if (type == QMetaType::UnknownType) continue;
			const bool isEnum = property.isEnumType() || property.isFlagType() || typeIsEnum(type);
			const bool isVariant = type == QMetaType::QVariant;
			const Value decoded = (isEnum || isVariant) ? Value() : fromVariant(variantOfType(type, nullptr));
			const bool readable = property.isReadable() && (isEnum || isVariant || !decoded.isNil());
			bool writable = property.isWritable() && (isEnum || isVariant);
			if (property.isWritable() && !writable)
			{
				// Try Lua values through the same converter as a script, without calling the setter.
				static const Value samples[] = {
					Value(false), Value(0), Value(0.5), Value(""), Value::newList(), Value::newMap()
				};
				QVariant converted;
				std::string error;
				const auto canWrite = [&](const Value &value)
				{
					return toVariant(value, type, QMetaEnum(), meta, converted, error);
				};
				writable = std::any_of(std::begin(samples), std::end(samples), canWrite) ||
					(!decoded.isNil() && canWrite(decoded));
			}
			if (!readable && !writable) continue;
			const QString access = writable ? (readable ? tr("read/write") : tr("write-only")) : tr("read-only");
			QString description = code(QString::fromLatin1(property.typeName())) + " &mdash; " + access.toHtmlEscaped();
			if (property.isEnumType())
			{
				QStringList keys;
				const auto enumeration = property.enumerator();
				for (int key = 0; key < enumeration.keyCount(); ++key)
					keys.append(code(QString::fromLatin1(enumeration.key(key))));
				if (!keys.isEmpty())
					description += "<br>" + keys.join(", ");
			}
			auto &group = i < meta->propertyOffset() ? inheritedProperties : properties;
			group.members.append(Member{QString::fromLatin1(property.name()), description});
		}

		Group ownSignals{tr("Signals"), {}}, inheritedSignals{tr("Inherited signals"), {}};
		for (int i = 0; i < meta->methodCount(); ++i)
		{
			const auto method = meta->method(i);
			if (method.methodType() != QMetaMethod::Signal) continue;
			const auto signature = method.methodSignature();
			if (meta->indexOfSignal(signature.constData()) != i) continue;
			QStringList args{QStringLiteral("widget")};
			const auto names = method.parameterNames();
			const auto types = method.parameterTypes();
			for (int arg = 0; arg < types.size(); ++arg)
			{
				const auto &type = types.at(arg);
				QString label = names.at(arg).isEmpty() ? QString("arg%1").arg(arg + 1) : QString::fromLatin1(names.at(arg));
				if (type == "QListWidgetItem*" || type == "QTreeWidgetItem*")
					label += tr(" (text or nil)");
				else if (type == "QTableWidgetItem*")
					label += tr(" ({row, column, text} or nil)");
				else if (method.parameterType(arg) == QMetaType::UnknownType || type.endsWith('*'))
					label += tr(" (nil)");
				args.append(label);
			}
			auto &group = i < meta->methodOffset() ? inheritedSignals : ownSignals;
			group.members.append(Member{QString::fromLatin1(signature),
				tr("Lua arguments: %1").arg(code(args.join(", ")))});
		}

		const auto appendGroup = [&entry](Group &group)
		{
			std::sort(group.members.begin(), group.members.end(), [](const Member &a, const Member &b)
			{
				return a.name.compare(b.name, Qt::CaseInsensitive) < 0;
			});
			entry.groups.append(std::move(group));
		};
		appendGroup(properties);
		appendGroup(ownSignals);
		appendGroup(inheritedProperties);
		appendGroup(inheritedSignals);
	}

	void ReferenceDialog::filter()
	{
		const auto *previous = results->currentItem();
		const int previousIndex = previous ? previous->data(Qt::UserRole).toInt() : -1;
		const QSignalBlocker blocker(results);
		results->clear();
		const QString query = search->text().trimmed();
		QListWidgetItem *selection = nullptr;
		for (int i = 0; i < catalog.size(); ++i)
		{
			auto &entry = catalog[i];
			if (scope->currentIndex() == 0 && entry.example.isEmpty()) continue;
			if (!entry.matchesName(query))
			{
				inspect(entry);
				const bool matches = std::any_of(entry.groups.cbegin(), entry.groups.cend(), [&query](const Group &group)
				{
					return std::any_of(group.members.cbegin(), group.members.cend(), [&query](const Member &member)
					{
						return member.name.contains(query, Qt::CaseInsensitive);
					});
				});
				if (!matches) continue;
			}
			const auto text = entry.aliases.isEmpty() ? entry.className :
				QString("%1 (%2)").arg(entry.aliases.first(), entry.className);
			auto *item = new QListWidgetItem(text, results);
			item->setData(Qt::UserRole, i);
			if (i == previousIndex) selection = item;
		}
		results->setCurrentItem(selection ? selection : results->item(0));
		const auto *current = results->currentItem();
		showWidget(current ? current->data(Qt::UserRole).toInt() : -1);
	}

	void ReferenceDialog::showWidget(int index)
	{
		currentExample.clear();
		copy->setEnabled(false);
		if (index < 0)
		{
			details->setPlainText(tr("No matching widgets. Try another search or select All Widgets."));
			return;
		}
		auto &entry = catalog[index];
		inspect(entry);
		QString html = "<h2>" + entry.className.toHtmlEscaped() + "</h2>";
		if (!entry.aliases.isEmpty())
			html += "<p>" + tr("Lua aliases: %1").arg(code(entry.aliases.join(", "))) + "</p>";
		if (entry.className == "QFrame" && entry.aliases.contains("line"))
			html += tr("<p><code>line</code> creates a horizontal rule by default.</p>");
		if (entry.groups.isEmpty())
		{
			details->setHtml(html + tr("<p>Qt could not create this widget to inspect it.</p>"));
			return;
		}

		const QString query = search->text().trimmed();
		const bool showAll = entry.matchesName(query);
		if (showAll && !entry.example.isEmpty())
			html += "<h3>" + tr("Lua example").toHtmlEscaped() + "</h3>" + highlightedCode(entry.example, details);
		html += tr("<p>Only properties that Lua can read or write are listed. Access labels describe what Lua supports. "
			"Pass a signal signature to <code>h:on(signature, fn)</code>. The first callback argument is "
			"always the widget handle.</p>");
		for (const auto &group : entry.groups)
		{
			QString rows;
			for (const auto &member : group.members)
			{
				if (showAll || member.name.contains(query, Qt::CaseInsensitive))
					rows += "<tr><td>" + code(member.name) + "</td><td>" + member.details + "</td></tr>";
			}
			if (!rows.isEmpty())
				html += "<h3>" + group.title.toHtmlEscaped() + "</h3><table cellspacing=\"6\">" + rows + "</table>";
		}
		details->setHtml(html);
		currentExample = entry.example;
		copy->setEnabled(!currentExample.isEmpty());
	}
#endif
}

QDialog *createReferenceDialog(QWidget *parent)
{
	return new ReferenceDialog(parent);
}

//----------------------------------------------------
// Tree builder
//----------------------------------------------------
#ifdef __QT_UI_TOOLS__
namespace
{
	struct Builder
	{
		QUiLoader loader;
		std::string err;
		QWidget *rootWidget = nullptr;

		static bool reservedKey(const std::string &k)
		{
			static const char *keys[] = { "class", "name", "layout", "row", "col", "column", "rowspan",
				"colspan", "stretch", "label", "tab", "align", "columns", "spacer", "on", nullptr };
			for (int i = 0; keys[i]; i++)
			{
				if (k == keys[i]) return true;
			}
			return false;
		}

		static int propertyPriority(const std::string &k)
		{
			static const char *early[] = { "minimum", "maximum", "decimals", "singleStep", "maxLength",
				"orientation", "editable", "readOnly", "tickPosition", "tickInterval", "wrapping",
				"pageStep", "items", "rowCount", "columnCount", "horizontalHeaderLabels", "verticalHeaderLabels",
				"frameShape", nullptr };
			static const char *late[] = { "value", "currentIndex", "currentText", "sliderPosition",
				"checked", "checkState", "currentRow", "visible", nullptr };
			for (int i = 0; early[i]; i++) if (k == early[i]) return 0;
			for (int i = 0; late[i]; i++) if (k == late[i]) return 2;
			return 1;
		}

		bool applyProperties(QObject *obj, const Value &spec, const std::string &path)
		{
			std::vector<const std::pair<std::string, Value> *> props;
			for (const auto &kv : spec.map)
			{
				if (!reservedKey(kv.first))
				{
					props.push_back(&kv);
				}
			}
			std::stable_sort(props.begin(), props.end(),
				[](const std::pair<std::string, Value> *a, const std::pair<std::string, Value> *b)
				{
					const int pa = propertyPriority(a->first), pb = propertyPriority(b->first);
					return pa != pb ? pa < pb : a->first < b->first;
				});
			for (const auto *kv : props)
			{
				std::string e;
				if (!setPropertyOnGui(obj, kv->first, kv->second, e))
				{
					err = path + ": " + e;
					return false;
				}
			}
			return true;
		}

		static Qt::Alignment alignmentOf(const Value &spec)
		{
			const Value *a = spec.find("align");
			int val = 0;
			if (a != nullptr)
			{
				const QMetaObject *qtNs = qtNamespaceMetaObject();
				const int idx = qtNs->indexOfEnumerator("Alignment");
				if (a->isString() && idx >= 0)
				{
					enumFromString(qtNs->enumerator(idx), a->string, val);
				}
				else if (a->isNumber())
				{
					val = static_cast<int>(a->number);
				}
			}
			return Qt::Alignment(val);
		}

		static int intOf(const Value &spec, const char *key, int def)
		{
			const Value *v = spec.find(key);
			return (v && v->isNumber()) ? static_cast<int>(v->number) : def;
		}

		static std::string stringOf(const Value &spec, const char *key)
		{
			const Value *v = spec.find(key);
			return (v && v->isString()) ? v->string : std::string();
		}

		// Places a finished widget or layout into its parent layout or container.
		bool place(QWidget *w, QLayout *l, QLayout *parentLayout, QWidget *parentWidget,
			const Value &spec, int index, int gridColumns, const std::string &path)
		{
			const int stretch = intOf(spec, "stretch", 0);
			const Qt::Alignment align = alignmentOf(spec);

			if (auto *box = qobject_cast<QBoxLayout *>(parentLayout))
			{
				if (w) box->addWidget(w, stretch, align);
				else box->addLayout(l, stretch);
				return true;
			}
			if (auto *grid = qobject_cast<QGridLayout *>(parentLayout))
			{
				int row = intOf(spec, "row", -1);
				int col = intOf(spec, "col", intOf(spec, "column", -1));
				if (row < 0 && col < 0)
				{
					row = index / gridColumns;
					col = index % gridColumns;
				}
				else if (row < 0 || col < 0)
				{
					err = path + ": grid items need both row and col";
					return false;
				}
				const int rs = intOf(spec, "rowspan", 1), cs = intOf(spec, "colspan", 1);
				if (w) grid->addWidget(w, row, col, rs, cs, align);
				else grid->addLayout(l, row, col, rs, cs, align);
				return true;
			}
			if (auto *form = qobject_cast<QFormLayout *>(parentLayout))
			{
				const std::string label = stringOf(spec, "label");
				if (!label.empty())
				{
					if (w) form->addRow(QString::fromUtf8(label.c_str()), w);
					else form->addRow(QString::fromUtf8(label.c_str()), l);
				}
				else
				{
					if (w) form->addRow(w);
					else form->addRow(l);
				}
				return true;
			}
			if (parentLayout != nullptr)
			{
				if (w) parentLayout->addWidget(w);
				else { err = path + ": nested layout not supported in this layout type"; return false; }
				return true;
			}

			// No layout: the parent widget must be a container with its own API.
			if (w == nullptr)
			{
				err = path + ": a layout must be inside a widget or another layout";
				return false;
			}
			std::string tabText = stringOf(spec, "tab");
			if (tabText.empty()) tabText = stringOf(spec, "title");
			if (tabText.empty()) tabText = w->objectName().toStdString();
			const QString tabTitle = QString::fromUtf8(tabText.c_str());

			if (auto *tabs = qobject_cast<QTabWidget *>(parentWidget)) { tabs->addTab(w, tabTitle); return true; }
			if (auto *stack = qobject_cast<QStackedWidget *>(parentWidget)) { stack->addWidget(w); return true; }
			if (auto *split = qobject_cast<QSplitter *>(parentWidget)) { split->addWidget(w); return true; }
			if (auto *tb = qobject_cast<QToolBox *>(parentWidget)) { tb->addItem(w, tabTitle); return true; }
			if (auto *sa = qobject_cast<QScrollArea *>(parentWidget)) { sa->setWidgetResizable(true); sa->setWidget(w); return true; }
			if (auto *mw = qobject_cast<QMainWindow *>(parentWidget)) { mw->setCentralWidget(w); return true; }
			if (auto *dw = qobject_cast<QDockWidget *>(parentWidget)) { dw->setWidget(w); return true; }
			err = path + ": parent " + parentWidget->metaObject()->className() + " needs a layout to hold children";
			return false;
		}

		static bool isContainerClass(QWidget *w)
		{
			return qobject_cast<QTabWidget *>(w) || qobject_cast<QStackedWidget *>(w) ||
				qobject_cast<QSplitter *>(w) || qobject_cast<QToolBox *>(w) ||
				qobject_cast<QScrollArea *>(w) || qobject_cast<QMainWindow *>(w) ||
				qobject_cast<QDockWidget *>(w);
		}

		QLayout *makeLayout(const std::string &name, QWidget *owner, const std::string &path)
		{
			bool ok = false;
			const QString cls = layoutClassFor(name, ok);
			if (!ok)
			{
				err = path + ": unknown layout '" + name + "' (use vbox, hbox, grid or form)";
				return nullptr;
			}
			QLayout *l = loader.createLayout(cls, owner);
			if (l == nullptr)
			{
				err = path + ": could not create layout " + cls.toStdString();
			}
			return l;
		}

		bool buildChildren(const Value &spec, QWidget *owner, QLayout *layout, const std::string &path)
		{
			const int gridColumns = std::max(1, intOf(spec, "columns", 2));
			int index = 0;
			for (size_t i = 0; i < spec.list.size(); i++)
			{
				const std::string childPath = path + "[" + std::to_string(i + 1) + "]";
				if (!buildNode(spec.list[i], owner, layout, index, gridColumns, childPath))
				{
					return false;
				}
				index++;
			}
			return true;
		}

		bool buildNode(const Value &spec, QWidget *parentWidget, QLayout *parentLayout,
			int index, int gridColumns, const std::string &path)
		{
			if (!spec.isMap() && !spec.isList())
			{
				err = path + ": expected a table";
				return false;
			}
			const Value *spacer = spec.find("spacer");
			const std::string cls = stringOf(spec, "class");
			const std::string layoutName = stringOf(spec, "layout");

			// Spacer / stretch item
			if (spacer != nullptr || (cls.empty() && layoutName.empty() && spec.find("stretch") != nullptr))
			{
				const int stretch = intOf(spec, "stretch", 1);
				if (auto *box = qobject_cast<QBoxLayout *>(parentLayout))
				{
					box->addStretch(stretch);
				}
				else if (auto *grid = qobject_cast<QGridLayout *>(parentLayout))
				{
					const bool vertical = spacer && spacer->isString() && spacer->string == "vertical";
					grid->addItem(new QSpacerItem(0, 0,
						vertical ? QSizePolicy::Minimum : QSizePolicy::Expanding,
						vertical ? QSizePolicy::Expanding : QSizePolicy::Minimum),
						intOf(spec, "row", index / gridColumns), intOf(spec, "col", index % gridColumns));
				}
				else
				{
					err = path + ": spacer must be inside a layout";
					return false;
				}
				return true;
			}

			// Pure layout node
			if (cls.empty())
			{
				if (layoutName.empty())
				{
					err = path + ": node needs a 'class' or 'layout'";
					return false;
				}
				QLayout *l = makeLayout(layoutName, nullptr, path);
				if (l == nullptr) return false;
				if (!applyProperties(l, spec, path) || !buildChildren(spec, parentWidget, l, path) ||
					!place(nullptr, l, parentLayout, parentWidget, spec, index, gridColumns, path))
				{
					delete l;
					return false;
				}
				return true;
			}

			// Widget node
			const QString qcls = widgetClassFor(cls);
			const std::string name = stringOf(spec, "name");
			const bool isRoot = (parentLayout == nullptr) && (parentWidget == nullptr);
			QWidget *w = loader.createWidget(qcls, parentWidget, QString::fromUtf8(name.c_str()));
			if (w == nullptr)
			{
				err = path + ": unknown widget class '" + cls + "'";
				return false;
			}
			if (isRoot)
			{
				rootWidget = w;
			}
			if (name.empty())
			{
				w->setObjectName(QString());
			}
			// "line" alias: a horizontal rule by default
			std::string lowerCls = cls;
			std::transform(lowerCls.begin(), lowerCls.end(), lowerCls.begin(), ::tolower);
			if (lowerCls == "line")
			{
				static_cast<QFrame *>(w)->setFrameShape(QFrame::HLine);
				static_cast<QFrame *>(w)->setFrameShadow(QFrame::Sunken);
			}

			QLayout *ownLayout = nullptr;
			const bool hasChildren = !spec.list.empty();
			if (!layoutName.empty())
			{
				ownLayout = makeLayout(layoutName, w, path);
				if (ownLayout == nullptr) return false;
			}
			else if (hasChildren && !isContainerClass(w))
			{
				ownLayout = loader.createLayout("QVBoxLayout", w);
			}

			if (!applyProperties(w, spec, path)) return false;
			if (hasChildren && !buildChildren(spec, w, ownLayout, path)) return false;

			if (isRoot)
			{
				return true;
			}
			if (parentLayout == nullptr && !isContainerClass(parentWidget))
			{
				// Child added to a widget that has no layout node: give it one.
				QLayout *existing = parentWidget->layout();
				if (existing == nullptr)
				{
					existing = loader.createLayout("QVBoxLayout", parentWidget);
				}
				return place(w, nullptr, existing, parentWidget, spec, index, gridColumns, path);
			}
			return place(w, nullptr, parentLayout, parentWidget, spec, index, gridColumns, path);
		}
	};
}
#endif

static QWidget *toolParent(void)
{
	return fceuToolWindowParent(consoleWindow);
}

static void finishRoot(QWidget *w)
{
	if (!w->isWindow())
	{
		w->setWindowFlags(w->windowFlags() | Qt::Window);
	}
	w->setAttribute(Qt::WA_DeleteOnClose, false);
	if (w->windowTitle().isEmpty())
	{
		w->setWindowTitle("Lua");
	}
}

//----------------------------------------------------
// Public API
//----------------------------------------------------
void init(void)
{
	if (mgr == nullptr)
	{
		Q_ASSERT(Manager::onGuiThread());
		mgr = new Manager();
	}
}

bool available(void)
{
#ifdef __QT_UI_TOOLS__
	return true;
#else
	return false;
#endif
}

bool onGuiThread(void)
{
	return Manager::onGuiThread();
}

int createDialog(const Value &spec, std::string &err)
{
	int id = 0;
	if (mgr == nullptr) { err = "ui not initialized"; return 0; }
#ifdef __QT_UI_TOOLS__
	mgr->gui([&]()
	{
		Builder b;
		Value root = spec;
		if (root.find("class") == nullptr)
		{
			root.set("class", Value("QDialog"));
		}
		if (!b.buildNode(root, nullptr, nullptr, 0, 1, "dialog"))
		{
			err = b.err;
			delete b.rootWidget;
			return;
		}
		QWidget *w = b.rootWidget;
		QWidget *parent = toolParent();
		if (parent != nullptr)
		{
			w->setParent(parent, w->windowFlags() | Qt::Window);
		}
		finishRoot(w);
		id = mgr->addRoot(w);
	});
#else
	err = "FCEUX was built without Qt UiTools; ui.dialog is unavailable";
#endif
	return id;
}

int loadUiFile(const std::string &path, std::string &err)
{
	int id = 0;
	if (mgr == nullptr) { err = "ui not initialized"; return 0; }
#ifdef __QT_UI_TOOLS__
	mgr->gui([&]()
	{
		QFile file(QString::fromUtf8(path.c_str()));
		if (!file.open(QIODevice::ReadOnly))
		{
			err = "cannot open '" + path + "'";
			return;
		}
		QUiLoader loader;
		QWidget *w = loader.load(&file, toolParent());
		if (w == nullptr)
		{
			err = "failed to load '" + path + "': " + loader.errorString().toStdString();
			return;
		}
		finishRoot(w);
		id = mgr->addRoot(w);
	});
#else
	err = "FCEUX was built without Qt UiTools; ui.load is unavailable";
#endif
	return id;
}

int findChild(int id, const std::string &name)
{
	int childId = 0;
	if (mgr == nullptr) return 0;
	mgr->gui([&]()
	{
		std::string err;
		QObject *obj = mgr->lookup(id, err);
		if (obj == nullptr) return;
		QObject *child = obj->findChild<QObject *>(QString::fromUtf8(name.c_str()));
		if (child != nullptr)
		{
			childId = mgr->registerObject(child, mgr->rootOf(id));
		}
	});
	return childId;
}

bool getProperty(int id, const std::string &name, Value &out, std::string &err)
{
	bool ok = false;
	if (mgr == nullptr) { err = "ui not initialized"; return false; }
	mgr->gui([&]()
	{
		QObject *obj = mgr->lookup(id, err);
		if (obj == nullptr) return;
		ok = getPropertyOnGui(obj, name, out, err);
	});
	return ok;
}

bool setProperty(int id, const std::string &name, const Value &v, std::string &err)
{
	bool ok = false;
	if (mgr == nullptr) { err = "ui not initialized"; return false; }
	mgr->gui([&]()
	{
		QObject *obj = mgr->lookup(id, err);
		if (obj == nullptr) return;
		ok = setPropertyOnGui(obj, name, v, err);
	});
	return ok;
}

bool callMethod(int id, const std::string &name, const std::vector<Value> &args, Value &ret, std::string &err)
{
	bool ok = false;
	if (mgr == nullptr) { err = "ui not initialized"; return false; }
	mgr->gui([&]()
	{
		QObject *obj = mgr->lookup(id, err);
		if (obj == nullptr) return;
		ok = callMethodOnGui(obj, name, args, ret, err);
	});
	return ok;
}

bool connectSignal(int id, const std::string &signal, int callbackRef, std::string &err)
{
	bool ok = false;
	if (mgr == nullptr) { err = "ui not initialized"; return false; }
	mgr->gui([&]()
	{
		QObject *obj = mgr->lookup(id, err);
		if (obj == nullptr) return;
		const QMetaMethod m = findSignal(obj, signal);
		if (!m.isValid())
		{
			err = std::string(obj->metaObject()->className()) + " has no signal '" + signal + "'";
			return;
		}
		auto rootIt = mgr->roots.find(mgr->rootOf(id));
		if (rootIt == mgr->roots.end() || rootIt->second.relay == nullptr)
		{
			err = "widget has no owning dialog";
			return;
		}
		if (rootIt->second.relay->addConnection(obj, m, id, callbackRef) < 0)
		{
			err = "could not connect to signal '" + signal + "'";
			return;
		}
		ok = true;
	});
	return ok;
}

bool widgetAction(int id, const std::string &action, std::string &err)
{
	bool ok = false;
	if (mgr == nullptr) { err = "ui not initialized"; return false; }
	mgr->gui([&]()
	{
		QObject *obj = mgr->lookup(id, err);
		if (obj == nullptr) return;
		QWidget *w = qobject_cast<QWidget *>(obj);
		if (w == nullptr)
		{
			err = "not a widget";
			return;
		}
		ok = true;
		if (action == "show")
		{
			w->show();
			if (w->isWindow())
			{
				w->raise();
				w->activateWindow();
			}
		}
		else if (action == "hide") w->hide();
		else if (action == "close") w->close();
		else if (action == "raise") { w->raise(); w->activateWindow(); }
		else if (action == "adjustSize") w->adjustSize();
		else if (action == "destroy")
		{
			const int rootId = mgr->rootOf(id);
			if (rootId == id)
			{
				mgr->destroyRoot(id);
			}
			else
			{
				mgr->idOf.erase(obj);
				mgr->entries.erase(id);
				w->hide();
				w->deleteLater();
			}
		}
		else
		{
			ok = false;
			err = "unknown action '" + action + "'";
		}
	});
	return ok;
}

int execDialog(int id, std::string &err)
{
	int result = -1;
	if (mgr == nullptr) { err = "ui not initialized"; return -1; }
	mgr->gui([&]()
	{
		QObject *obj = mgr->lookup(id, err);
		if (obj == nullptr) return;
		QDialog *d = qobject_cast<QDialog *>(obj);
		if (d == nullptr)
		{
			err = "exec requires a QDialog";
			return;
		}
		result = d->exec();
	});
	return result;
}

bool isValid(int id)
{
	bool valid = false;
	if (mgr == nullptr) return false;
	mgr->gui([&]()
	{
		std::string err;
		valid = mgr->lookup(id, err) != nullptr;
	});
	return valid;
}

std::string objectName(int id)
{
	std::string name;
	if (mgr == nullptr) return name;
	mgr->gui([&]()
	{
		std::string err;
		QObject *obj = mgr->lookup(id, err);
		if (obj) name = obj->objectName().toStdString();
	});
	return name;
}

std::string className(int id)
{
	std::string name;
	if (mgr == nullptr) return name;
	mgr->gui([&]()
	{
		std::string err;
		QObject *obj = mgr->lookup(id, err);
		if (obj) name = obj->metaObject()->className();
	});
	return name;
}

void destroyAll(void)
{
	if (mgr == nullptr) return;
	// Drop queued events now so a restarted script never sees stale callbacks,
	// then delete the widgets on the GUI thread without waiting for it.
	mgr->invalidateEvents();
	if (Manager::onGuiThread())
	{
		mgr->destroyAllOnGui();
	}
	else
	{
		QMetaObject::invokeMethod(mgr, [](){ mgr->destroyAllOnGui(); }, Qt::QueuedConnection);
	}
}

bool hasPendingEvents(void)
{
	return mgr != nullptr && mgr->pending.load() > 0;
}

void setUpdateRegistered(bool enabled)
{
	if (mgr != nullptr)
	{
		mgr->setUpdateRegistered(enabled);
	}
}

std::vector<Event> takeEvents(void)
{
	if (mgr == nullptr) return std::vector<Event>();
	return mgr->takeEvents();
}

std::string messageBox(const std::string &text, const std::string &type, const std::string &icon)
{
	std::string answer = "ok";
	if (mgr == nullptr) return answer;
	mgr->gui([&]()
	{
		QMessageBox::StandardButtons buttons = QMessageBox::Ok;
		QMessageBox::Icon mbIcon = QMessageBox::Information;
		QString title = "Notice";

		if (type == "yesno") buttons = QMessageBox::Yes | QMessageBox::No;
		else if (type == "yesnocancel") buttons = QMessageBox::Yes | QMessageBox::No | QMessageBox::Cancel;
		else if (type == "okcancel") buttons = QMessageBox::Ok | QMessageBox::Cancel;
		else if (type == "abortretryignore") buttons = QMessageBox::Abort | QMessageBox::Retry | QMessageBox::Ignore;

		if (icon == "question") { mbIcon = QMessageBox::Question; title = "Question"; }
		else if (icon == "warning") { mbIcon = QMessageBox::Warning; title = "Warning"; }
		else if (icon == "error") { mbIcon = QMessageBox::Critical; title = "Error"; }

		QMessageBox box(mbIcon, title, QString::fromUtf8(text.c_str()), buttons, consoleWindow);
		switch (box.exec())
		{
			case QMessageBox::Yes:    answer = "yes"; break;
			case QMessageBox::No:     answer = "no"; break;
			case QMessageBox::Cancel: answer = "cancel"; break;
			case QMessageBox::Abort:  answer = "abort"; break;
			case QMessageBox::Retry:  answer = "retry"; break;
			case QMessageBox::Ignore: answer = "ignore"; break;
			default:                  answer = "ok"; break;
		}
	});
	return answer;
}

std::string fileDialog(bool save, const std::string &filter)
{
	std::string path;
	if (mgr == nullptr) return path;
	mgr->gui([&]()
	{
		const QString f = filter.empty() ? QString("All files (*)") : QString::fromUtf8(filter.c_str());
		QString result = save
			? QFileDialog::getSaveFileName(consoleWindow, "Lua: Save File", QString(), f)
			: QFileDialog::getOpenFileName(consoleWindow, "Lua: Open File", QString(), f);
		path = result.toStdString();
	});
	return path;
}

} // namespace LuaUi
