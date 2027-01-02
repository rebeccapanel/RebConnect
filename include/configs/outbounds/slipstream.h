#pragma once
#include "include/configs/outbounds/extracore.h"

namespace Configs
{
    inline const QStringList slipstreamCongestionModes = {"", "bbr", "dcubic"};

    struct SlipstreamRelease {
        QString asset;
        QString sha256;
    };

    SlipstreamRelease SlipstreamAsset();

    bool SlipnetIsSlipstream(const QString &link);

    class slipstream : public extracore
    {
        public:
        slipstream() { socksPort = 10853; }

        QString domain;
        QStringList resolvers = {"8.8.8.8", "1.1.1.1"};
        QStringList authoritative;
        QString cert_path;
        QString congestion_control;
        int keep_alive_interval = 0;
        bool gso = false;
        QString socks_username;
        QString socks_password;

        bool ParseFromLink(const QString& link) override;
        bool ParseFromJson(const QJsonObject& object) override;
        QString ExportToLink() override;
        QJsonObject ExportToJson() override;
        QJsonObject ExportIdentity() override;
        BuildResult Build() override;
        QString Prepare() override;
        QString Arguments() const;

        QString DisplayAddress() override;
        QString DisplayType() override;
        SecurityInfo GetSecurity() override;
        void Validate(Validation::Issues& issues) override;
        void StripForeignState(Validation::Issues& issues) override;
    };
}
