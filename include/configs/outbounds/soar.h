#pragma once
#include "include/configs/common/Outbound.h"

namespace Configs
{
    inline const QStringList soarTcpModes = {"", "auto", "on", "only", "off"};
    inline const QStringList soarDefaultResolvers = {"8.8.8.8", "1.1.1.1"};

    namespace Checks {
        QString SoarPublicKey(const QString &text);
        QString SoarResolver(const QString &text);
    }

    class soar : public outbound
    {
        public:
        QString zone;
        QString public_key;
        QStringList resolvers = soarDefaultResolvers;
        QString tcp;
        bool discovery = false;
        QString country;
        int safe_qname = 0;
        int max_qname = 0;
        QString hold;
        int max_inflight = 0;
        int max_path_window = 0;
        int max_answer = 0;
        int max_streams = 0;

        bool ParseFromLink(const QString& link) override;
        bool ParseFromJson(const QJsonObject& object) override;
        QString ExportToLink() override;
        QJsonObject ExportToJson() override;
        QJsonObject ExportIdentity() override;
        BuildResult Build() override;

        QString DisplayAddress() override;
        QString DisplayType() override;
        SecurityInfo GetSecurity() override;
        void Validate(Validation::Issues& issues) override;

        bool HasServerEndpoint() override { return false; }
    };
}
