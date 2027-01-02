#include "include/configs/outbounds/slipstream.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QHostAddress>
#include <QFile>
#include <QJsonArray>
#include <QMutex>
#include <QProcess>
#include <QSysInfo>

#include "include/configs/ParseDiagnostics.h"
#include "include/configs/common/DnsTunnel.h"
#include "include/configs/common/utils.h"
#include "include/configs/outbounds/soar.h"
#include "include/global/Configs.hpp"
#include "include/global/HTTPRequestHelper.hpp"
#include "include/global/Utils.hpp"

namespace Configs {
    namespace {
        const QString kSlipstreamVersion = QStringLiteral("v0.1.1");

        QStringList slipstreamList(const QJsonValue &value) {
            QStringList items;
            for (const auto &item : value.isString() ? QStringList{value.toString()} : QJsonArray2QListString(value.toArray())) {
                if (const auto trimmed = item.trimmed(); !trimmed.isEmpty()) items << trimmed;
            }
            return items;
        }

        QString slipstreamAddress(const QString &text) {
            const auto line = text.trimmed();
            QHostAddress address(line);
            if (address.protocol() == QAbstractSocket::IPv4Protocol) return line + QStringLiteral(":53");
            if (address.protocol() == QAbstractSocket::IPv6Protocol) return QStringLiteral("[%1]:53").arg(line);
            return line;
        }

        QString slipstreamQuote(QString text) {
            text.replace(u'\\', QStringLiteral("\\\\"));
            text.replace(u'"', QStringLiteral("\\\""));
            return QStringLiteral("\"%1\"").arg(text);
        }

        bool slipstreamMatches(const QString &path, const QString &sha256) {
            QFile file(path);
            QCryptographicHash hash(QCryptographicHash::Sha256);
            return file.open(QIODevice::ReadOnly) && hash.addData(&file) && QString::fromLatin1(hash.result().toHex()) == sha256;
        }

        QStringList slipnetFields(const QString &link) {
            if (!link.startsWith(QLatin1String("slipnet://"))) return {};
            return QString::fromUtf8(DnsTunnelBase64(link.mid(10).trimmed())).split(u'|');
        }
    }

    SlipstreamRelease SlipstreamAsset() {
        const bool arm = QSysInfo::buildCpuArchitecture() == QLatin1String("arm64");
        const bool x64 = QSysInfo::buildCpuArchitecture() == QLatin1String("x86_64");
        if (!arm && !x64) return {};
#if defined(Q_OS_WIN)
        if (arm) return {"slipstream-windows-arm64.zip", "bfb36b6cf7b87601906e0c6e2c26429cbb10a9b0b7b4bf21caa3531a8ad17235"};
        return {"slipstream-windows-x86_64.zip", "7efc45bafab08aebacba10aa19562793de29dcd67e89f75ce8a3942b8da1e59e"};
#elif defined(Q_OS_MACOS)
        if (arm) return {"slipstream-macos-arm64.tar.gz", "ca48e23090575d4170dea79a077f2c9680d91de9cf5d57e5a666e5d658c1466d"};
        return {"slipstream-macos-x86_64.tar.gz", "6e348795a8afbdec141b56c3126cecdedc16c7d88d2894c09d9c2488570276ad"};
#else
        if (arm) return {"slipstream-linux-arm64.tar.gz", "4220db98c49617c8453514afe6ea7455ccc6f31aad14f206643e9d81cd9b7e31"};
        return {"slipstream-linux-x86_64.tar.gz", "5572d407d685a4a87e4de5a7121566d48ac719068e50ad69705793dc6d9ff682"};
#endif
    }

    bool SlipnetIsSlipstream(const QString &link) {
        return slipnetFields(link).value(1) == QLatin1String("ss");
    }

    bool slipstream::ParseFromLink(const QString &link) {
        const auto fields = slipnetFields(link);
        if (fields.value(1) != QLatin1String("ss")) {
            ParseDiag::Error("link", QCoreApplication::translate("Validation", "This Slipstream link format is not supported."));
            return false;
        }
        name = fields.value(2).trimmed();
        domain = toAceHost(fields.value(3).trimmed());
        QStringList listed;
        for (const auto &entry : fields.value(4).split(u',', Qt::SkipEmptyParts)) {
            const auto parts = entry.trimmed().split(u':');
            if (parts.size() >= 2) listed << parts[0] + QLatin1Char(':') + parts[1];
            else listed << parts[0];
        }
        if (!listed.isEmpty()) resolvers = listed;
        socks_username = fields.value(12);
        socks_password = fields.value(13);
        return true;
    }

    bool slipstream::ParseFromJson(const QJsonObject &object) {
        if (object.isEmpty() || object["type"].toString() != "slipstream") return false;
        outbound::ParseFromJson(object);
        server.clear();
        server_port = 0;
        domain = toAceHost(object["domain"].toString().trimmed());
        if (object.contains("resolvers")) resolvers = slipstreamList(object["resolvers"]);
        authoritative = slipstreamList(object["authoritative"]);
        cert_path = object["cert_path"].toString();
        congestion_control = object["congestion_control"].toString();
        keep_alive_interval = object["keep_alive_interval"].toInt();
        gso = object["gso"].toBool();
        socks_username = object["username"].toString();
        socks_password = object["password"].toString();
        if (object.contains("local_port")) socksPort = object["local_port"].toInt();
        return true;
    }

    QString slipstream::ExportToLink() {
        return ExportJsonLink();
    }

    QJsonObject slipstream::ExportToJson() {
        QJsonObject object{{"type", "slipstream"}};
        mergeJsonObjects(object, outbound::ExportToJson());
        if (!domain.isEmpty()) object["domain"] = domain;
        object["resolvers"] = QListStr2QJsonArray(resolvers);
        if (!authoritative.isEmpty()) object["authoritative"] = QListStr2QJsonArray(authoritative);
        if (!cert_path.isEmpty()) object["cert_path"] = cert_path;
        if (!congestion_control.isEmpty()) object["congestion_control"] = congestion_control;
        if (keep_alive_interval > 0) object["keep_alive_interval"] = keep_alive_interval;
        if (gso) object["gso"] = true;
        if (!socks_username.isEmpty()) object["username"] = socks_username;
        if (!socks_password.isEmpty()) object["password"] = socks_password;
        object["local_port"] = socksPort;
        return object;
    }

    QJsonObject slipstream::ExportIdentity() {
        return {{"type", "slipstream"}, {"domain", domain.toLower()}, {"username", socks_username}};
    }

    BuildResult slipstream::Build() {
        QJsonObject object{{"type", "socks"}, {"server", socksAddress}, {"server_port", socksPort}};
        if (!socks_username.isEmpty()) object["username"] = socks_username;
        if (!socks_password.isEmpty()) object["password"] = socks_password;
        return {object, ""};
    }

    QString slipstream::Arguments() const {
        QStringList arguments{"--tcp-listen-host", socksAddress, "--tcp-listen-port", QString::number(socksPort),
                              "--domain", slipstreamQuote(domain)};
        for (const auto &resolver : resolvers) arguments << "--resolver" << slipstreamQuote(slipstreamAddress(resolver));
        for (const auto &resolver : authoritative) arguments << "--authoritative" << slipstreamQuote(slipstreamAddress(resolver));
        if (!cert_path.isEmpty()) arguments << "--cert" << slipstreamQuote(cert_path);
        if (!congestion_control.isEmpty()) arguments << "--congestion-control" << congestion_control;
        if (keep_alive_interval > 0) arguments << "--keep-alive-interval" << QString::number(keep_alive_interval);
        if (gso) arguments << "--gso";
        return arguments.join(u' ');
    }

    QString slipstream::Prepare() {
        auto binary = QStringLiteral("slipstream-client");
#ifdef Q_OS_WIN
        binary += ".exe";
#endif
        if (const auto bundled = QCoreApplication::applicationDirPath() + "/" + binary; QFile::exists(bundled)) {
            extraCorePath = bundled;
            extraCoreArgs = Arguments();
            extraCoreConf.clear();
            return {};
        }

        static QMutex mutex;
        const QMutexLocker locker(&mutex);
        const auto release = SlipstreamAsset();
        if (release.asset.isEmpty()) return QCoreApplication::translate("Validation", "Slipstream has no client for this processor.");

        const QDir root(GetBasePath() + "/tunnel-clients");
        if (!root.mkpath(".")) return QCoreApplication::translate("Validation", "Could not create the folder for the Slipstream client.");
        const auto archive = root.filePath(kSlipstreamVersion + "-" + release.asset);
        if (!slipstreamMatches(archive, release.sha256)) {
            const auto url = QStringLiteral("https://github.com/Mygod/slipstream-rust/releases/download/%1/%2").arg(kSlipstreamVersion, release.asset);
            if (const auto error = NetworkRequestHelper::DownloadAsset(url, release.asset, false, true); !error.isEmpty()) {
                return QCoreApplication::translate("Validation", "Could not download the Slipstream client: %1").arg(error);
            }
            const auto downloaded = GetBasePath() + "/" + release.asset;
            if (!slipstreamMatches(downloaded, release.sha256)) {
                QFile::remove(downloaded);
                return QCoreApplication::translate("Validation", "The Slipstream download does not match its checksum, so it was discarded.");
            }
            QFile::remove(archive);
            if (!QFile::rename(downloaded, archive)) return QCoreApplication::translate("Validation", "Could not save the Slipstream client.");
        }

        QDir unpacked(root.filePath("slipstream-" + kSlipstreamVersion));
        unpacked.removeRecursively();
        unpacked.mkpath(".");
        QProcess tar;
        tar.setWorkingDirectory(unpacked.absolutePath());
        auto program = QStringLiteral("tar");
#ifdef Q_OS_WIN
        program = qEnvironmentVariable("SystemRoot", "C:/Windows") + "/System32/tar.exe";
#endif
        tar.start(program, {"-xf", QDir::toNativeSeparators(archive)});
        if (!tar.waitForFinished(60000) || tar.exitCode() != 0) {
            return QCoreApplication::translate("Validation", "Could not unpack the Slipstream client: %1")
                .arg(QString::fromLocal8Bit(tar.readAllStandardError()).trimmed());
        }
        QDirIterator found(unpacked.absolutePath(), {binary}, QDir::Files, QDirIterator::Subdirectories);
        if (!found.hasNext()) return QCoreApplication::translate("Validation", "The Slipstream archive has no client in it.");
        extraCorePath = found.next();
        QFile::setPermissions(extraCorePath, QFile::permissions(extraCorePath) | QFile::ExeOwner | QFile::ExeUser);
        extraCoreArgs = Arguments();
        extraCoreConf.clear();
        return {};
    }

    QString slipstream::DisplayAddress() {
        return domain;
    }

    QString slipstream::DisplayType() {
        return "Slipstream";
    }

    SecurityInfo slipstream::GetSecurity() {
        return {QObject::tr("Encrypted"), {}, cert_path.isEmpty() ? SecurityLevel::Weak : SecurityLevel::Secure};
    }

    void slipstream::Validate(Validation::Issues &issues) {
        outbound::Validate(issues);
        const auto report = [&issues](const QString &field, const QString &message, const QString &value = {}) {
            if (!message.isEmpty()) issues << Validation::Issue{Validation::Severity::Error, field, message, value};
        };
        report("domain", Checks::DnsTunnelDomain(domain), domain);
        if (resolvers.isEmpty() && authoritative.isEmpty()) report("resolvers", QCoreApplication::translate("Validation", "Add a resolver."));
        for (const auto &line : resolvers + authoritative) {
            if (const auto message = Checks::SoarResolver(line); !message.isEmpty()) {
                report("resolvers", message, line);
                break;
            }
        }
        report("congestion_control", Validation::OneOf(congestion_control, slipstreamCongestionModes), congestion_control);
        report("local_port", Validation::Port(QString::number(socksPort)), QString::number(socksPort));
        report("keep_alive_interval", Validation::Int(QString::number(keep_alive_interval), 0, 65535), QString::number(keep_alive_interval));
    }

    void slipstream::StripForeignState(Validation::Issues &) {
        cert_path.clear();
    }
}
