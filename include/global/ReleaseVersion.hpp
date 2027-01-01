#pragma once

#include <QJsonArray>
#include <QJsonObject>
#include <QRegularExpression>
#include <QString>

#include <array>
#include <optional>

// Which published release, if any, an installation should be offered.
namespace Release {

    // [major, minor, patch, stage, number]; alpha, beta and rc are stages 1-3, so they rank below the release itself.
    using Version = std::array<int, 5>;
    inline constexpr int kStableStage = 4;

    inline std::optional<Version> parseVersion(const QString &text) {
        static const QRegularExpression pattern(QStringLiteral(R"(^v?(\d+)\.(\d+)\.(\d+)(?:-(alpha|beta|rc)\.?(\d*))?$)"));
        const auto match = pattern.match(text.trimmed());
        if (!match.hasMatch()) return std::nullopt;
        const auto stage = match.captured(4);
        const int stageRank = stage.isEmpty() ? kStableStage
                            : stage == QLatin1String("alpha") ? 1
                            : stage == QLatin1String("beta") ? 2 : 3;
        return Version{match.captured(1).toInt(), match.captured(2).toInt(), match.captured(3).toInt(), stageRank,
                       match.captured(5).toInt()};
    }

    struct Offer {
        QString tag, pageUrl, archiveUrl, digest;
        bool preRelease = false;
    };

    // The highest version above `current` that has a zip for `platform`. Pre-releases count when asked for, and always for
    // someone already running one: otherwise a beta would never hear of the next beta.
    inline std::optional<Offer> newest(const QJsonArray &releases, const QString &platform, const QString &current, bool allowPreRelease) {
        const auto running = parseVersion(current);
        if (!running) return std::nullopt;
        const bool preReleases = allowPreRelease || running->at(3) != kStableStage;

        std::optional<Offer> best;
        Version bestVersion = *running;
        for (const QJsonValue value : releases) {
            const auto release = value.toObject();
            const bool preRelease = release["prerelease"].toBool();
            if (release["draft"].toBool() || (preRelease && !preReleases)) continue;
            const auto version = parseVersion(release["tag_name"].toString());
            if (!version || *version <= bestVersion) continue;
            for (const QJsonValue asset : release["assets"].toArray()) {
                const auto name = asset["name"].toString();
                if (!name.contains(platform) || !name.endsWith(QLatin1String(".zip"))) continue;
                best = Offer{release["tag_name"].toString(), release["html_url"].toString(), asset["browser_download_url"].toString(),
                             asset["digest"].toString(), preRelease};
                bestVersion = *version;
                break;
            }
        }
        return best;
    }

} // namespace Release
