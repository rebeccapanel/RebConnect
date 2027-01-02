#include "include/configs/outbounds/soar.h"

#include <QCoreApplication>
#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QUrl>

#include "include/configs/ParseDiagnostics.h"
#include "include/configs/common/DnsTunnel.h"
#include "include/configs/common/utils.h"
#include "include/global/Utils.hpp"

namespace Configs {
    namespace {
        constexpr qsizetype kSoarMaxLinkSize = 64 * 1024;

        QByteArray soarKeyBytes(const QString &text) {
            const auto bytes = DnsTunnelBase64(text.trimmed());
            return bytes.size() == 32 ? bytes : QByteArray();
        }

        QStringList soarList(const QJsonValue &value) {
            QStringList items;
            for (const auto &item : value.isString() ? QStringList{value.toString()} : QJsonArray2QListString(value.toArray())) {
                if (const auto trimmed = item.trimmed(); !trimmed.isEmpty()) items << trimmed;
            }
            return items;
        }

        bool soarRefuse(const QString &message, const QString &value = {}) {
            ParseDiag::Error("link", message, value);
            return false;
        }
    }

    namespace Checks {
        QString SoarPublicKey(const QString &text) {
            if (!soarKeyBytes(text).isEmpty()) return {};
            return QCoreApplication::translate("Validation", "Use the server's public key: 32 bytes in base64, as the server prints it.");
        }

        QString SoarResolver(const QString &text) {
            const auto line = text.trimmed();
            if (line.isEmpty() || !QHostAddress(line).isNull()) return {};
            const auto colon = line.lastIndexOf(u':');
            if (colon > 0) {
                auto host = line.left(colon);
                if (host.startsWith(u'[') && host.endsWith(u']')) host = host.mid(1, host.size() - 2);
                else if (host.contains(u':')) host.clear();
                bool ok = false;
                const int port = line.mid(colon + 1).toInt(&ok);
                if (ok && port > 0 && port < 65536 && !QHostAddress(host).isNull()) return {};
            }
            return QCoreApplication::translate("Validation", "A resolver is an IP address with an optional port.");
        }
    }

    bool soar::ParseFromLink(const QString &link) {
        if (link.size() > kSoarMaxLinkSize) return soarRefuse(QCoreApplication::translate("Validation", "The link is too long."));
        const auto separator = link.indexOf(QLatin1String("://"));
        if (separator < 0) return false;
        const auto scheme = link.left(separator).toLower();
        auto payload = link.mid(separator + 3).trimmed();
        for (const QChar mark : {u'#', u'?'}) {
            if (const auto at = payload.indexOf(mark); at >= 0) payload = payload.left(at);
        }
        const auto document = QJsonDocument::fromJson(DnsTunnelBase64(payload));
        if (!document.isObject()) return soarRefuse(QCoreApplication::translate("Validation", "The link is damaged: its payload is not a JSON object."));
        const auto root = document.object();
        const auto version = (scheme == QLatin1String("unbar") ? root.value("v") : root.value("version")).toVariant().toString().trimmed();
        if (version != QLatin1String("1")) return soarRefuse(QCoreApplication::translate("Validation", "This Soar link version is not supported."), version.left(16));

        QStringList listed;
        if (scheme == QLatin1String("unbar")) {
            name = root.value("name").toString().trimmed();
            zone = toAceHost(root.value("zone").toString().trimmed());
            public_key = root.value("pubkey").toString().trimmed();
            discovery = root.value("resolverMode").toString().compare(QLatin1String("DISCOVERY"), Qt::CaseInsensitive) == 0;
            country = root.value("country").toString().trimmed().toUpper();
            listed = soarList(root.value("resolvers"));
        } else {
            const auto schema = root.value("schema").toString().trimmed().toLower();
            if (schema != QLatin1String("whitedns.profile")) {
                return soarRefuse(QCoreApplication::translate("Validation", "This Soar link format is not supported."), schema.left(64));
            }
            const auto profile = root.value("profile").toObject();
            const auto remote = profile.value("server").toObject();
            name = profile.value("name").toString().trimmed();
            zone = toAceHost(remote.value("domain").toString().trimmed());
            public_key = remote.value("public_key").toString().trimmed();
            listed = soarList(remote.value("resolvers"));
        }
        resolvers = listed.isEmpty() && !discovery ? soarDefaultResolvers : listed;
        return true;
    }

    bool soar::ParseFromJson(const QJsonObject &object) {
        if (object.isEmpty() || object["type"].toString() != "soar") return false;
        outbound::ParseFromJson(object);
        server.clear();
        server_port = 0;
        if (object.contains("zone")) zone = toAceHost(object["zone"].toString().trimmed());
        if (object.contains("public_key")) public_key = object["public_key"].toString().trimmed();
        discovery = object["discovery"].toBool();
        if (object.contains("resolvers")) resolvers = soarList(object["resolvers"]);
        else if (discovery) resolvers.clear();
        tcp = object["tcp"].toString();
        country = object["country"].toString();
        safe_qname = object["safe_qname"].toInt();
        max_qname = object["max_qname"].toInt();
        hold = object["hold"].toString();
        max_inflight = object["max_inflight"].toInt();
        max_path_window = object["max_path_window"].toInt();
        max_answer = object["max_answer"].toInt();
        max_streams = object["max_streams"].toInt();
        return true;
    }

    QString soar::ExportToLink() {
        QJsonObject remote{{"domain", zone}, {"public_key", public_key}};
        QJsonObject root;
        if (discovery) {
            root = {{"v", 1}, {"name", name}, {"zone", zone}, {"pubkey", public_key}, {"resolverMode", "DISCOVERY"},
                    {"resolvers", QListStr2QJsonArray(resolvers)}, {"country", country}};
        } else {
            remote["resolvers"] = QListStr2QJsonArray(resolvers);
            root = {{"schema", "whitedns.profile"}, {"version", 1}, {"profile", QJsonObject{{"name", name}, {"server", remote}}}};
        }
        const auto payload = QJsonDocument(root).toJson(QJsonDocument::Compact).toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals);
        return (discovery ? QStringLiteral("unbar://") : QStringLiteral("soar://")) + QString::fromLatin1(payload);
    }

    QJsonObject soar::ExportToJson() {
        QJsonObject object{{"type", "soar"}};
        mergeJsonObjects(object, outbound::ExportToJson());
        if (!zone.isEmpty()) object["zone"] = zone;
        if (!public_key.isEmpty()) object["public_key"] = public_key;
        if (!resolvers.isEmpty()) object["resolvers"] = QListStr2QJsonArray(resolvers);
        if (!tcp.isEmpty()) object["tcp"] = tcp;
        if (discovery) object["discovery"] = true;
        if (discovery && !country.isEmpty()) object["country"] = country;
        if (safe_qname > 0) object["safe_qname"] = safe_qname;
        if (max_qname > 0) object["max_qname"] = max_qname;
        if (const auto text = hold.trimmed(); !text.isEmpty()) object["hold"] = text;
        if (max_inflight > 0) object["max_inflight"] = max_inflight;
        if (max_path_window > 0) object["max_path_window"] = max_path_window;
        if (max_answer > 0) object["max_answer"] = max_answer;
        if (max_streams > 0) object["max_streams"] = max_streams;
        return object;
    }

    QJsonObject soar::ExportIdentity() {
        return {{"type", "soar"}, {"zone", zone.toLower()}, {"public_key", public_key.trimmed()}};
    }

    BuildResult soar::Build() {
        QJsonObject object{{"type", "soar"}};
        const auto base = outbound::Build();
        if (!base.error.isEmpty()) return {{}, base.error};
        mergeJsonObjects(object, base.object);
        auto settings = ExportToJson();
        settings.remove("tag");
        mergeJsonObjects(object, settings);
        return {object, ""};
    }

    QString soar::DisplayAddress() {
        return zone;
    }

    QString soar::DisplayType() {
        return "Soar";
    }

    SecurityInfo soar::GetSecurity() {
        return {QObject::tr("Encrypted"), {}, SecurityLevel::Secure};
    }

    void soar::Validate(Validation::Issues &issues) {
        outbound::Validate(issues);
        const auto report = [&issues](const QString &field, const QString &message, const QString &value = {}) {
            if (!message.isEmpty()) issues << Validation::Issue{Validation::Severity::Error, field, message, value};
        };
        report("zone", Checks::DnsTunnelDomain(zone), zone);
        report("public_key", Checks::SoarPublicKey(public_key), public_key);
        report("tcp", Validation::OneOf(tcp, soarTcpModes), tcp);
        if (resolvers.isEmpty() && !discovery) report("resolvers", QCoreApplication::translate("Validation", "Add a resolver or turn discovery on."));
        for (const auto &line : resolvers) {
            if (const auto message = Checks::SoarResolver(line); !message.isEmpty()) {
                report("resolvers", message, line);
                break;
            }
        }
        if (const auto text = hold.trimmed(); !text.isEmpty()) report("hold", Validation::Duration(text), text);
    }
}
