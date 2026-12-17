#pragma once

#include <QByteArray>
#include <QString>
#include <QVariant>

// Apple's XML property lists, as OpenCore's config.plist uses them.
// Dictionaries become QVariantMap, arrays QVariantList, <string> QString,
// <data> QByteArray, <integer> qlonglong, <real> double, <true/>/<false/> bool
// and <date> QDateTime, so a file read and written again keeps every type.
namespace Plist {
QVariant parse(const QByteArray &xml, QString *error = nullptr);
QByteArray serialize(const QVariant &root);
}
