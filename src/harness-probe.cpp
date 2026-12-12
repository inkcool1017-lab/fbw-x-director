#include "harness-sdk.h"

#include <QCoreApplication>
#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSaveFile>
#include <QTemporaryDir>
#include <QUuid>
#include <exception>

int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    const auto args = app.arguments();
    if (args.size() != 4) return 2;
    const auto scratch = QDir(args[2]).absolutePath();
    QTemporaryDir isolated(QDir(scratch).filePath("harness-qa-XXXXXX"));
    if (!isolated.isValid()) return 2;
    const auto project = QDir(isolated.path()).filePath("独立 制作项目");
    if (!QDir().mkpath(project)) return 2;
    const auto patchPath = QDir(isolated.path()).filePath("sonnet-probe.yml");
    const QJsonObject provider{{"api", "anthropic-messages"}, {"baseURL", "https://api.anthropic.com"},
        {"apiKeyEnv", "FBWX_PROBE_NO_PROVIDER_CREDENTIAL"},
        {"models", QJsonArray{QJsonObject{{"id", "claude-sonnet-5-5"}, {"input", QJsonArray{"text", "image"}}}}}};
    const QJsonArray patch{QJsonObject{{"id", "llm-pi-ai"}, {"config", QJsonObject{
        {"providers", QJsonObject{{"fbwx-sonnet", provider}}}}}}};
    QSaveFile patchFile(patchPath);
    const auto patchBytes = QJsonDocument(patch).toJson();
    if (!patchFile.open(QIODevice::WriteOnly) || patchFile.write(patchBytes) != patchBytes.size() || !patchFile.commit()) return 2;
    const auto original = QUuid::createUuid().toString(QUuid::WithoutBraces);
    QJsonObject result{{"scope", "sdk_session_lifecycle"}, {"model", "claude-sonnet-5-5"},
        {"model_prompts_sent", 0}, {"production_requests_sent", 0}};
    try {
        {
            HarnessSdk harness(args[1], isolated.path(), patchPath);
            result["server"] = harness.initialize(isolated.path());
            harness.setDirectory(original, project);
            harness.wait(original);
            harness.shutdown();
        }
        {
            HarnessSdk harness(args[1], isolated.path(), patchPath);
            harness.initialize(isolated.path());
            harness.resume(original);
            result["original_session_restored"] = harness.directory(original) == project;
            harness.wait(original);
            bool rejected = false;
            try {
                harness.resume(QUuid::createUuid().toString(QUuid::WithoutBraces));
            } catch (const std::exception &) {
                rejected = true;
            }
            result["unknown_session_rejected"] = rejected;
            harness.shutdown();
        }
        result["passed"] = result["original_session_restored"].toBool() && result["unknown_session_rejected"].toBool();
    } catch (const std::exception &error) {
        result["passed"] = false;
        result["error"] = QString::fromLocal8Bit(error.what());
    }
    QSaveFile report(args[3]);
    const auto bytes = QJsonDocument(result).toJson();
    if (!report.open(QIODevice::WriteOnly) || report.write(bytes) != bytes.size() || !report.commit()) return 2;
    return result["passed"].toBool() ? 0 : 1;
}
