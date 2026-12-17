#include "plist.h"

#include <QDateTime>
#include <QXmlStreamReader>
#include <QXmlStreamWriter>

namespace {

QVariant readValue(QXmlStreamReader &xml);

QVariant readDict(QXmlStreamReader &xml) {
    QVariantMap map;
    QString key;
    while (xml.readNextStartElement()) {
        if (xml.name() == QLatin1String("key")) {
            key = xml.readElementText();
        } else {
            map.insert(key, readValue(xml));
            key.clear();
        }
    }
    return map;
}

QVariant readArray(QXmlStreamReader &xml) {
    QVariantList list;
    while (xml.readNextStartElement())
        list.append(readValue(xml));
    return list;
}

QVariant readValue(QXmlStreamReader &xml) {
    const auto name = xml.name();
    if (name == QLatin1String("dict"))
        return readDict(xml);
    if (name == QLatin1String("array"))
        return readArray(xml);
    if (name == QLatin1String("string"))
        return xml.readElementText();
    if (name == QLatin1String("data"))
        return QByteArray::fromBase64(xml.readElementText().simplified().remove(' ').toLatin1());
    if (name == QLatin1String("integer"))
        return xml.readElementText().trimmed().toLongLong();
    if (name == QLatin1String("real"))
        return xml.readElementText().trimmed().toDouble();
    if (name == QLatin1String("true")) {
        xml.skipCurrentElement();
        return true;
    }
    if (name == QLatin1String("false")) {
        xml.skipCurrentElement();
        return false;
    }
    if (name == QLatin1String("date"))
        return QDateTime::fromString(xml.readElementText().trimmed(), Qt::ISODate);
    xml.raiseError(QStringLiteral("Unknown element <%1>").arg(name.toString()));
    return {};
}

void writeValue(QXmlStreamWriter &xml, const QVariant &value) {
    switch (value.typeId()) {
    case QMetaType::QVariantMap: {
        xml.writeStartElement("dict");
        const QVariantMap map = value.toMap();
        for (auto it = map.begin(); it != map.end(); ++it) {
            xml.writeTextElement("key", it.key());
            writeValue(xml, it.value());
        }
        xml.writeEndElement();
        break;
    }
    case QMetaType::QVariantList: {
        xml.writeStartElement("array");
        for (const QVariant &item : value.toList())
            writeValue(xml, item);
        xml.writeEndElement();
        break;
    }
    case QMetaType::QByteArray:
        xml.writeTextElement("data", QString::fromLatin1(value.toByteArray().toBase64()));
        break;
    case QMetaType::Bool:
        xml.writeEmptyElement(value.toBool() ? "true" : "false");
        break;
    case QMetaType::Int:
    case QMetaType::UInt:
    case QMetaType::LongLong:
    case QMetaType::ULongLong:
        xml.writeTextElement("integer", QString::number(value.toLongLong()));
        break;
    case QMetaType::Double:
        xml.writeTextElement("real", QString::number(value.toDouble()));
        break;
    case QMetaType::QDateTime:
        xml.writeTextElement("date", value.toDateTime().toUTC().toString(Qt::ISODate));
        break;
    default:
        xml.writeTextElement("string", value.toString());
    }
}

} // namespace

QVariant Plist::parse(const QByteArray &data, QString *error) {
    QXmlStreamReader xml(data);
    QVariant root;
    if (xml.readNextStartElement() && xml.name() == QLatin1String("plist") && xml.readNextStartElement())
        root = readValue(xml);
    else if (!xml.hasError())
        xml.raiseError(QStringLiteral("Not a property list"));
    if (xml.hasError()) {
        if (error)
            *error = xml.errorString();
        return {};
    }
    return root;
}

QByteArray Plist::serialize(const QVariant &root) {
    QByteArray out;
    QXmlStreamWriter xml(&out);
    xml.setAutoFormatting(true);
    xml.setAutoFormattingIndent(-1);
    xml.writeStartDocument();
    xml.writeDTD("<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" "
                 "\"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">");
    xml.writeStartElement("plist");
    xml.writeAttribute("version", "1.0");
    writeValue(xml, root);
    xml.writeEndElement();
    xml.writeEndDocument();
    return out;
}
