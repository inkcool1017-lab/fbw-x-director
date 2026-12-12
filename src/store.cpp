#include "store.h"
#include "documents.h"
#include "image-production.h"
#include "access.h"
#include "direction-review.h"
#include "direction-trial.h"
#include "model-selection.h"
#include "asset-inspection.h"
#include "direction-contract.h"
#include "direction-design.h"
#include "edit-plan.h"
#include "unified-agent.h"
#include "native-protected-media.h"
#include "production-overview.h"
#include <QtCore/private/qzipreader_p.h>
#include <QtCore/private/qzipwriter_p.h>
#include <algorithm>
#include <cmath>
#include <windows.h>

namespace {
Object protectedObject(const QByteArray &bytes) {
    // Keep repeated UI reads off the DPAPI path. The ciphertext hash changes on
    // every saved update; the cache is bounded and local to each native thread.
    static thread_local QCache<QByteArray,Object> cache(16*1024*1024);
    auto key=QCryptographicHash::hash(bytes,QCryptographicHash::Sha256);
    if(auto value=cache.object(key))return *value;
    auto plain=Access::unprotect(bytes);QJsonParseError error;
    auto doc=QJsonDocument::fromJson(plain,&error);
    if(error.error!=QJsonParseError::NoError||!doc.isObject())throw Failure("本机私有记录无法读取");
    auto value=doc.object();cache.insert(key,new Object(value),qMax(1,plain.size()));return value;
}
const QStringList fields = {"title",  "source", "spec",   "analysis", "facts",  "bible",
                            "scenes", "shots",  "assets", "timeline", "reviews"};
const QStringList tracks = {"video", "dialogue", "music", "effects", "subtitle"};
const QStringList reviewKinds = {"technical", "visual",   "motion", "normal_speed",
                                 "listening", "adoption", "scene",  "episode", "storyboard", "direction", "asset", "direction_trial"};
// Legacy review hashes use sorted JSON with spaces and preserve floating-point tokens.
// Read those tokens from the stored document before Qt normalizes numeric values.
class LegacyJson {
  public:
    explicit LegacyJson(const QByteArray &bytes) : bytes_(bytes) {}
    QMap<QByteArray, QPair<QByteArray, QByteArray>> object() {
        skipSpace();
        ++position_;
        QMap<QByteArray, QPair<QByteArray, QByteArray>> properties;
        skipSpace();
        while (bytes_.at(position_) != '}') {
            auto name = stringToken();
            auto key = QJsonDocument::fromJson("[" + name + "]").array().first().toString().toUtf8();
            skipSpace();
            ++position_;
            properties[key] = {name, value()};
            skipSpace();
            if (bytes_.at(position_) != ',')
                break;
            ++position_;
        }
        ++position_;
        return properties;
    }
    QByteArray value() {
        skipSpace();
        char first = bytes_.at(position_);
        if (first == '{')
            return encode(object());
        if (first == '"')
            return stringToken();
        if (first == '[') {
            ++position_;
            QList<QByteArray> values;
            skipSpace();
            while (bytes_.at(position_) != ']') {
                values << value();
                skipSpace();
                if (bytes_.at(position_) != ',')
                    break;
                ++position_;
            }
            ++position_;
            return "[" + values.join(", ") + "]";
        }
        int start = position_;
        while (position_ < bytes_.size() && !QByteArray(" \t\r\n,]}").contains(bytes_.at(position_)))
            ++position_;
        return bytes_.mid(start, position_ - start);
    }
    static QByteArray encode(const QMap<QByteArray, QPair<QByteArray, QByteArray>> &properties) {
        QList<QByteArray> values;
        for (const auto &property : properties)
            values << property.first + ": " + property.second;
        return "{" + values.join(", ") + "}";
    }

  private:
    const QByteArray &bytes_;
    int position_ = 0;
    void skipSpace() {
        while (position_ < bytes_.size() && QByteArray(" \t\r\n").contains(bytes_.at(position_)))
            ++position_;
    }
    QByteArray stringToken() {
        skipSpace();
        int start = position_++;
        while (position_ < bytes_.size()) {
            char next = bytes_.at(position_++);
            if (next == '\\')
                ++position_;
            else if (next == '"')
                break;
        }
        return bytes_.mid(start, position_ - start);
    }
};
QString legacyContextHash(const QByteArray &bytes) {
    auto properties = LegacyJson(bytes).object();
    for (auto it = properties.begin(); it != properties.end();) {
        if (it.key() == "reviews" || !fields.contains(QString::fromUtf8(it.key())))
            it = properties.erase(it);
        else
            ++it;
    }
    return QString::fromLatin1(
        QCryptographicHash::hash(LegacyJson::encode(properties), QCryptographicHash::Sha256).toHex());
}
QString string(const Object &o, const char *key) { return o.value(key).toString(); }
Object findObject(const Array &array, const QString &id) {
    for (const auto &value : array)
        if (value.toObject()["id"].toString() == id)
            return value.toObject();
    return {};
}
void require(bool condition, const QString &message) {
    if (!condition)
        throw Failure(message);
}
bool finite(const QJsonValue &v) { return v.isDouble() && std::isfinite(v.toDouble()); }
QString validFile(const QString &file) {
    require(QRegularExpression("^[a-f0-9]{64}\\.(?:[a-z0-9]{2,5}|markdown)$").match(file).hasMatch(),
            "媒体路径格式不正确");
    return file;
}
Object shotBasis(const Object &project, const Object &shot) {
    auto bible = DirectionContract::withoutSourceBindings(project["bible"].toObject());
    bible.remove("production_status");
    Object basis{{"shot", shot}, {"bible", bible}};
    Array refs;
    for (const auto &id : shot["asset_ids"].toArray()) {
        auto asset = findObject(project["assets"].toArray(), id.toString());
        refs.append(asset);
    }
    basis["references"] = refs;
    basis["scene"] = findObject(project["scenes"].toArray(), shot["scene_id"].toString());
    auto stripped = shot;
    stripped.remove("imageReview");
    stripped.remove("wan_prompt");
    stripped.remove("wan_prompt_basis");
    stripped.remove("wan_skill_sha256");
    stripped.remove("video_prompt");
    stripped.remove("video_prompt_basis");
    stripped.remove("video_prompt_family");
    stripped.remove("video_prompt_selection_id");
    stripped.remove("video_prompt_rule_proof");
    basis["shot"] = stripped;
    return basis;
}
} // namespace

QString uid(const QString &prefix) {
    return prefix + "-" + QUuid::createUuid().toString(QUuid::Id128).left(12);
}
double nowSeconds() { return QDateTime::currentMSecsSinceEpoch() / 1000.0; }
QByteArray json(const QJsonValue &v, bool pretty) {
    const auto format = pretty ? QJsonDocument::Indented : QJsonDocument::Compact;
    return v.isArray() ? QJsonDocument(v.toArray()).toJson(format)
                       : QJsonDocument(v.toObject()).toJson(format);
}
QString digest(const QJsonValue &v) {
    return QString::fromLatin1(QCryptographicHash::hash(json(v), QCryptographicHash::Sha256).toHex());
}
QByteArray readBytes(const QString &path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        throw Failure("无法读取文件 " + path + " · " + file.errorString());
    return file.readAll();
}
Object readJson(const QString &path) {
    QJsonParseError error;
    auto doc = QJsonDocument::fromJson(readBytes(path), &error);
    if (error.error != QJsonParseError::NoError || !doc.isObject())
        throw Failure("JSON 文件格式不正确 " + path);
    return doc.object();
}
void writeBytes(const QString &path, const QByteArray &bytes) {
    const auto directory = QFileInfo(path).absolutePath();
    if (!QDir().mkpath(directory))
        throw FileWriteFailure({{"path", path}, {"stage", "directory"}, {"qt_error", QJsonValue::Null},
            {"qt_error_string", "无法创建父目录"}, {"expected_bytes", double(bytes.size())}, {"written_bytes", 0}});
    QSaveFile file(path);
    file.setDirectWriteFallback(false);
    auto failure = [&](const QString &stage, qint64 written) {
        return FileWriteFailure({{"path", path}, {"stage", stage}, {"qt_error", int(file.error())},
            {"qt_error_string", file.errorString()}, {"expected_bytes", double(bytes.size())}, {"written_bytes", double(written)}});
    };
    if (!file.open(QIODevice::WriteOnly)) throw failure("open", 0);
    const auto written = file.write(bytes);
    if (written != bytes.size()) throw failure("write", written);
    if (!file.commit()) throw failure("commit", written);
}
QByteArray decryptCredential(const QString &path) {
    const auto bytes = readBytes(path);
    DATA_BLOB input{DWORD(bytes.size()), reinterpret_cast<BYTE *>(const_cast<char *>(bytes.constData()))},
        output{};
    if (!CryptUnprotectData(&input, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &output))
        throw Failure("加密凭据无法读取，请使用保存时的 Windows 账户");
    const QByteArray secret(reinterpret_cast<char *>(output.pbData), output.cbData);
    SecureZeroMemory(output.pbData, output.cbData);
    LocalFree(output.pbData);
    return secret;
}
void encryptCredential(const QString &path, const QByteArray &secret) {
    require(secret.size() >= 8 && secret.size() <= 500 && !secret.contains('\n'), "密钥格式不正确");
    DATA_BLOB input{DWORD(secret.size()), reinterpret_cast<BYTE *>(const_cast<char *>(secret.constData()))},
        output{};
    if (!CryptProtectData(&input, L"FBW-X Director", nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN,
                          &output))
        throw Failure("无法加密保存凭据");
    const QByteArray encrypted(reinterpret_cast<char *>(output.pbData), output.cbData);
    LocalFree(output.pbData);
    writeBytes(path, encrypted);
}
QString timecode(double seconds, int fps) {
    auto frame = qRound64(qMax(0., seconds) * fps);
    return QString("%1:%2:%3:%4")
        .arg(frame / (fps * 3600), 2, 10, QChar('0'))
        .arg(frame / (fps * 60) % 60, 2, 10, QChar('0'))
        .arg(frame / fps % 60, 2, 10, QChar('0'))
        .arg(frame % fps, 2, 10, QChar('0'));
}

Store::Store(QString directory, QString connection)
    : directory_(QDir(directory).absolutePath()),
      connection_(connection.isEmpty() ? uid("store") : connection) {
    for (const QString &part : {QString(), QString("media"), QString("exports"), QString("work")})
        QDir().mkpath(directory_ + "/" + part);
    db_ = QSqlDatabase::addDatabase("QSQLITE", connection_);
    db_.setDatabaseName(directory_ + "/production.sqlite3");
    db_.setConnectOptions("QSQLITE_BUSY_TIMEOUT=15000");
    if (!db_.open()) throw Failure("无法打开项目数据库 " + db_.lastError().text());
    // A project is read by the UI while media and director workers persist receipts.
    // Prefer WAL on local storage so those reads do not block receipt commits.
    QSqlQuery journal(db_);
    journal.exec("PRAGMA journal_mode=WAL");
    journal.finish();
    query("PRAGMA foreign_keys=ON");
    query("CREATE TABLE IF NOT EXISTS projects(id TEXT PRIMARY KEY,revision INTEGER,body TEXT,updated REAL)");
    query("CREATE TABLE IF NOT EXISTS history(project TEXT,revision INTEGER,body TEXT,note TEXT,created "
          "REAL,PRIMARY KEY(project,revision))");
    query("CREATE TABLE IF NOT EXISTS media(id TEXT PRIMARY KEY,project TEXT,body TEXT)");
    query("CREATE TABLE IF NOT EXISTS jobs(id TEXT PRIMARY KEY,project TEXT,kind TEXT,status TEXT,body "
          "TEXT,updated REAL)");
    query("CREATE TABLE IF NOT EXISTS settings(name TEXT PRIMARY KEY,body TEXT)");
    query("CREATE TABLE IF NOT EXISTS canvases(project TEXT PRIMARY KEY,revision INTEGER NOT NULL,body BLOB NOT NULL)");
    query("CREATE INDEX IF NOT EXISTS jobs_status_updated ON jobs(status,updated)");
}
Store::~Store() {
    db_.close();
    db_ = {};
    QSqlDatabase::removeDatabase(connection_);
}
QSqlQuery Store::query(const QString &sql, const QVariantList &values) const {
    QSqlQuery result(db_);
    if (!result.prepare(sql)) throw Failure("无法准备项目存储操作 " + result.lastError().text());
    for (const auto &value : values)
        result.addBindValue(value);
    if (!result.exec()) throw Failure("项目存储失败 " + result.lastError().text());
    return result;
}
Array Store::projects() const {
    Array result;
    auto q = query("SELECT id,revision,body,updated FROM projects ORDER BY updated DESC");
    while (q.next()) {
        auto p = QJsonDocument::fromJson(q.value(2).toByteArray()).object();
        result.append(Object{{"id", q.value(0).toString()},
                             {"revision", q.value(1).toInt()},
                             {"title", p["title"]},
                             {"updated", q.value(3).toDouble()}});
    }
    return result;
}
Object Store::get(const QString &id) const {
    auto q = query("SELECT body FROM projects WHERE id=?", {id});
    require(q.next(), "项目不存在");
    auto bytes = q.value(0).toByteArray();
    auto doc = QJsonDocument::fromJson(bytes);
    require(doc.isObject(), "项目文档损坏");
    auto project = DirectionContract::projectView(doc.object());
    auto reviews = project["reviews"].toArray();
    if (reviews.isEmpty())
        return project;
    auto nativeHash = contextHash(project);
    QString legacyHash;
    for (int i = 0; i < reviews.size(); ++i) {
        auto review = reviews[i].toObject();
        auto hash = review["contextHash"].toString();
        if (hash.isEmpty() || hash == nativeHash)
            continue;
        if (legacyHash.isEmpty())
            legacyHash = legacyContextHash(bytes);
        if (hash == legacyHash) {
            review["contextHash"] = nativeHash;
            reviews[i] = review;
        }
    }
    project["reviews"] = reviews;
    return project;
}
void Store::deleteProject(const QString &id) {
    require(!id.isEmpty() && !get(id).isEmpty(), "项目不存在或已删除");
    QStringList files;
    for (const auto &value : media(id)) {
        const auto file = value.toObject()["file"].toString();
        if (!file.isEmpty()) files.append(file);
    }
    query("BEGIN IMMEDIATE");
    try {
        query("DELETE FROM history WHERE project=?", {id});
        query("DELETE FROM media WHERE project=?", {id});
        query("DELETE FROM jobs WHERE project=?", {id});
        query("DELETE FROM canvases WHERE project=?", {id});
        query("DELETE FROM projects WHERE id=?", {id});
        query("DELETE FROM settings WHERE name LIKE ?", {QString("%" + id + "%")});
        query("COMMIT");
    } catch (...) {
        query("ROLLBACK");
        throw;
    }
    for (const auto &file : files) QFile::remove(directory_ + "/media/" + validFile(file));
}
Object Store::getRevision(const QString &id, int revision) const {
    auto q = query("SELECT body FROM history WHERE project=? AND revision=?", {id, revision});
    require(q.next(), "项目历史依据不存在，请读取当前项目后继续");
    const auto document = QJsonDocument::fromJson(q.value(0).toByteArray());
    require(document.isObject(), "项目历史依据无法读取");
    return DirectionContract::projectView(document.object());
}
bool Store::canRebaseDirection(const Object &before, const Object &current) {
    if (before["id"] != current["id"] || before["schema"] != current["schema"]) return false;
    for (const auto &field : fields)
        if (field != "reviews" && field != "assets" && before[field] != current[field]) return false;
    const auto previousAssets = before["assets"].toArray(), currentAssets = current["assets"].toArray();
    if (previousAssets.size() != currentAssets.size()) return false;
    for (int i = 0; i < previousAssets.size(); ++i) {
        auto previous = previousAssets[i].toObject(), present = currentAssets[i].toObject();
        const auto previousVersions = previous["versions"].toArray(), presentVersions = present["versions"].toArray();
        if (previousVersions.size() > presentVersions.size()) return false;
        for (int index = 0; index < previousVersions.size(); ++index)
            if (previousVersions[index] != presentVersions[index]) return false;
        previous.remove("versions"); present.remove("versions");
        if (previous != present) return false;
    }
    return true;
}
bool Store::canRebaseShotPrompt(const Object &before, const Object &current, const QString &shotId) {
    if (shotId.isEmpty() || before["id"] != current["id"] || before["spec"] != current["spec"] ||
        ModelSelection::state(before) != ModelSelection::state(current)) return false;
    const auto previous = findObject(before["shots"].toArray(), shotId);
    const auto present = findObject(current["shots"].toArray(), shotId);
    return !previous.isEmpty() && previous == present && shotBasis(before, previous) == shotBasis(current, present);
}
Object Store::freshProject(const QString &title, const QString &source) {
    return {{"schema", 2},
            {"id", uid("prj")},
            {"revision", 1},
            {"title", title},
            {"source", source},
            {"spec",
             Object{{"width", 1280}, {"height", 720}, {"fps", 24}, {"kind", "短片"}, {"targetDuration", 60}}},
            {"analysis", Object{}},
            {"bible", Object{{"visual", ""}, {"space", ""}, {"sound", ""}, {"version", 1}}},
            {"facts", Array{}},
            {"scenes", Array{}},
            {"shots", Array{}},
            {"assets", Array{}},
            {"timeline", Array{}},
            {"reviews", Array{}}};
}
Object Store::create(const QString &title, const QString &source) {
    auto p = freshProject(title, source);
    validate(p);
    require(db_.transaction(), "无法开始创建项目");
    try {
        query("INSERT INTO projects VALUES(?,?,?,?)", {string(p, "id"), 1, json(p), nowSeconds()});
        query("INSERT INTO history VALUES(?,?,?,?,?)",
              {string(p, "id"), 1, json(p), "创建项目", nowSeconds()});
        require(db_.commit(), "创建提交失败");
    } catch (...) {
        db_.rollback();
        throw;
    }
    return p;
}
QString Store::contextHash(const Object &p) {
    Object selected;
    for (const auto &key : fields)
        if (key != "reviews")
            selected[key] = p[key];
    return digest(selected);
}
Object Store::latestReview(const Object &project, const QString &kind, const QString &media,
                           const QString &target) {
    Object latest{{"kind", kind}, {"status", "unverified"}};
    for (const auto &value : project["reviews"].toArray()) {
        const auto review = value.toObject();
        if (review["kind"] == kind && (media.isEmpty() || review["media_id"].toString() == media) &&
            (target.isEmpty() || review["target"].toString() == target))
            latest = review;
    }
    if (kind != "storyboard" && kind != "asset" && latest.contains("id") && latest["contextHash"].toString() != contextHash(project)) {
        latest["recorded_status"] = latest.value("status");
        latest["status"] = "stale";
    }
    return latest;
}
QString Store::storyboardBasis(const Object &project, const Object &shot) {
    auto basis = shotBasis(project, shot);
    auto design = basis["shot"].toObject();
    design.remove("storyboard");
    design.remove("storyboard_review");
    basis["shot"] = design;
    auto bible = basis["bible"].toObject();
    bible.remove("generation_groups");
    basis["bible"] = bible;
    Array references;
    for (const auto &value : basis["references"].toArray()) {
        auto asset = value.toObject();
        asset["versions"] = Array{findObject(asset["versions"].toArray(), asset["adopted"].toString())};
        references.append(asset);
    }
    basis["references"] = references;
    const auto spec = project["spec"].toObject();
    basis["spec"] = Object{{"width", spec["width"]}, {"height", spec["height"]}};
    basis["source"] = project["source"];
    return digest(basis);
}
Object Store::storyboardReview(const Object &project, const Object &shot, const Object &media) {
    auto review = latestReview(project, "storyboard", media["id"].toString(), shot["id"].toString());
    if (review.contains("id") && (review["design_basis"] != storyboardBasis(project, shot) ||
                                  review["media_sha256"] != media["sha256"])) {
        review["recorded_status"] = review.value("status");
        review["status"] = "stale";
    }
    return review;
}
void Store::requireAssetReviews(const Object &project, const Array &shotIds, bool automatic) const {
    for (const auto &id : shotIds) {
        const auto shot = findObject(project["shots"].toArray(), id.toString());
        for (const auto &assetId : shot["asset_ids"].toArray()) {
            const auto asset = findObject(project["assets"].toArray(), assetId.toString());
            const auto version = findObject(asset["versions"].toArray(), asset["adopted"].toString());
            require(!version.isEmpty(), QString("镜头 %1 的资产「%2」尚未选用。%3").arg(
                id.toString(), asset["title"].toString(assetId.toString()),
                asset["versions"].toArray().isEmpty()
                    ? "可将项目内已有素材添加为该资产的候选，再审查和选用"
                    : "请检查已有候选，通过后选用版本"));
            AssetReview::requireForProduction(*this, project, asset,
                medium(version["media_id"].toString(), project["id"].toString()), automatic);
        }
    }
}
void Store::requireStoryboardReviews(const Object &project, const Array &shotIds, bool automatic) const {
    requireAssetReviews(project, shotIds, automatic);
    if (storyboardInputState(project).value("mode") == "prompt_only") {
        for (const auto &id : shotIds)
            require(!findObject(project.value("shots").toArray(), id.toString()).isEmpty(), "制作分组包含不存在的摄影镜头");
        return;
    }
    for (const auto &id : shotIds) {
        const auto shot = findObject(project["shots"].toArray(), id.toString());
        require(!shot.isEmpty(), "制作分组包含不存在的摄影镜头");
        const auto board = shot["storyboard"].toString();
        if (board.isEmpty()) {
            require(!automatic, "摄影镜头 " + id.toString() +
                    " 尚无已采用分镜，请生成或检查实际图片后调用 select_storyboard");
            require(!latestReview(project, "storyboard", {}, id.toString()).contains("id"),
                    "摄影镜头的分镜尚未采用，请完成当前分镜核验");
            continue;
        }
        const auto review = storyboardReview(project, shot, medium(board, project["id"].toString()));
        // Imported legacy projects retain their recorded manual checks. Once a
        // candidate enters automatic review, its current design must pass it.
        if (!review.contains("id")) {
            require(!automatic, "摄影镜头 " + id.toString() +
                    " 缺少当前图片的结构化实际审查，请调用 inspect_image(shot_id=" + id.toString() +
                    ", media_id=" + board + ")，通过后调用 select_storyboard");
            continue;
        }
        require(review["status"] == "passed",
                "分镜自动审查待完成或需返修 · " + shot["title"].toString(id.toString()));
        require(!automatic ||
                    (QStringList{"storyboard_auto", "direct_pixel_review"}.contains(review["method"].toString()) &&
                     !review["evidence"].toString().trimmed().isEmpty()),
                "摄影镜头 " + id.toString() + " 的历史分镜记录缺少实际观察依据，请调用 inspect_image(shot_id=" +
                id.toString() + ", media_id=" + board + ") 按当前图片复核");
        const auto bytes = readBytes(mediaPath(board, project["id"].toString()));
        require(QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex()) == review["media_sha256"],
                "分镜图片文件已改变，请重新审查");
    }
}
void Store::requireAutomaticProduction(const Object &project, const QString &target, const QString &purpose,
                                       const Array &shotIds) const {
    if (purpose == "video") {
        require(!shotIds.isEmpty(), "自动导演视频需先保存真实摄影镜头或制作组关联，再核对设计和分镜");
        requireStoryboardReviews(project, shotIds, true);
    } else if (purpose == "storyboard") {
        requireStoryboardImageProduction();
        requireAssetReviews(project, Array{target}, true);
    } else if (purpose == "asset") {
        const auto asset = findObject(project["assets"].toArray(), target);
        for (const auto &value : asset["generation"].toObject()["reference_asset_ids"].toArray()) {
            const auto base = findObject(project["assets"].toArray(), value.toString());
            const auto version = findObject(base["versions"].toArray(), base["adopted"].toString());
            require(!version.isEmpty(), "基础资产尚未采用，请先核对基础候选 · " + base["title"].toString());
            AssetReview::requireForProduction(*this, project, base,
                medium(version["media_id"].toString(), project["id"].toString()), true);
        }
    }
}
Object Store::reviewState(const Object &project, const Object &media) {
    QStringList required{"technical"};
    const auto kind = media["kind"].toString();
    if (kind == "image" || kind == "video") required.append("visual");
    if (kind == "video") required.append({"motion", "normal_speed"});
    if (kind == "audio" || (kind == "video" && media["audio"].toBool(true))) required.append("listening");
    required.append("adoption");
    Object dimensions;
    Array pending;
    bool failed = false;
    for (const auto &dimension : required) {
        auto review = latestReview(project, dimension, media["id"].toString());
        if (!review["media_sha256"].toString().isEmpty() && review["media_sha256"] != media["sha256"])
            review["status"] = "stale";
        dimensions[dimension] = review;
        if (review["status"] != "passed") pending.append(dimension);
        failed = failed || review["status"] == "failed";
    }
    QString status = "pending";
    if (failed) status = "needs_revision";
    if (pending.isEmpty()) status = "adopted";
    return {{"media_id", media["id"]}, {"sha256", media["sha256"]}, {"dimensions", dimensions},
            {"pending", pending}, {"ready", pending.isEmpty()},
            {"status", status}};
}
void Store::validate(const Object &p) const {
    require(p["title"].isString() && !p["title"].toString().trimmed().isEmpty() &&
                p["title"].toString().size() <= 120,
            "项目名称需为 1–120 字");
    require(p["source"].isString() && p["source"].toString().toUtf8().size() <= 300000,
            "原稿需为 300 KB 以内的文字");
    const auto spec = p["spec"].toObject();
    if (spec.contains("kind"))
        require(spec["kind"].isString(), "作品形态需为文字");
    if (spec.contains("targetDuration"))
        require(finite(spec["targetDuration"]) && spec["targetDuration"].toDouble() > 0,
                "目标时长需为大于零的有效秒数");
    require(QList<int>{24, 25, 30, 50, 60}.contains(spec["fps"].toInt()), "帧率需为 24 / 25 / 30 / 50 / 60");
    for (const auto &key : {"width", "height"}) {
        double value = spec[key].toDouble();
        require(finite(spec[key]) && value >= 64 && value <= 4096 && value == std::floor(value) &&
                    int(value) % 2 == 0,
                "宽高需为 64–4096 的偶数像素");
    }
    require(p["analysis"].isObject() && p["bible"].isObject(), "导演基准格式不正确");
    for (const auto &key : {"facts", "scenes", "shots", "assets", "timeline", "reviews"}) {
        require(p[key].isArray() && p[key].toArray().size() <= 3000, QString(key) + " 格式或数量不正确");
        QSet<QString> ids;
        for (const auto &value : p[key].toArray()) {
            auto object = value.toObject();
            auto id = string(object, "id");
            require(value.isObject() &&
                        QRegularExpression("^[\\p{L}\\p{N}_-]{1,100}$").match(id).hasMatch() &&
                        !ids.contains(id),
                    QString(key) + " 编号缺失或重复");
            ids.insert(id);
        }
    }
    QMap<QString, QString> sourceDocuments;
    for (const auto &value : p["facts"].toArray()) {
        auto f = value.toObject();
        require(QStringList{"source_fact", "confirmed_decision", "proposal", "unknown"}.contains(
                    string(f, "kind")),
                "事实分类不正确");
        if (string(f, "kind") == "source_fact") {
            auto source = string(p, "source");
            const auto mediaId = string(f, "source_media_id");
            if (!mediaId.isEmpty()) {
                if (!sourceDocuments.contains(mediaId)) {
                    require(medium(mediaId, string(p, "id"))["kind"] == "document", "事实来源需为项目内文档");
                    sourceDocuments[mediaId] = Documents::read(mediaPath(mediaId, string(p, "id")))["text"].toString();
                }
                source = sourceDocuments[mediaId];
            }
            require(!string(f, "quote").isEmpty() && source.contains(string(f, "quote")),
                    "事实引用必须逐字出现在原稿或 source_media_id 指定的项目文档中");
        }
        if (string(f, "kind") == "confirmed_decision" && f.contains("source_job_id")) {
            const auto source = job(string(f, "source_job_id"));
            require(source["project"] == p["id"] && source["kind"] == "agent" &&
                        !string(f, "quote").isEmpty() &&
                        source["payload"].toObject()["text"].toString().contains(string(f, "quote")),
                    "用户决定需引用本项目真实用户消息与原文");
            require(source["payload"].toObject()["actor"].toString() != "codex", "导演执行记录不能登记成用户原话确认");
        }
    }
    auto shots = p["shots"].toArray(), assets = p["assets"].toArray(), scenes = p["scenes"].toArray();
    for (const auto &v : assets) {
        auto a = v.toObject();
        if (a.contains("generation")) {
            require(a["generation"].isObject(), "资产 generation 需为对象");
            ImageProduction::validate(a["generation"].toObject());
        }
        require(!string(a, "title").trimmed().isEmpty(), "资产名称不能为空");
        require(a["versions"].isArray(), "资产版本格式不正确");
        if (!string(a, "shot_id").isEmpty())
            require(!findObject(shots, string(a, "shot_id")).isEmpty(), "资产镜号不存在");
        QSet<QString> versions;
        for (const auto &version : a["versions"].toArray()) {
            auto item = version.toObject();
            auto id = string(item, "id");
            require(!id.isEmpty() && !versions.contains(id), "资产版本号缺失或重复");
            versions.insert(id);
            medium(string(item, "media_id"), string(p, "id"));
        }
        require(string(a, "adopted").isEmpty() || versions.contains(string(a, "adopted")),
                "资产定稿版本不存在");
    }
    for (const auto &v : shots) {
        auto s = v.toObject();
        require(string(s, "scene_id").isEmpty() || !findObject(scenes, string(s, "scene_id")).isEmpty(),
                "分镜场次不存在");
        require(finite(s["duration"]) && s["duration"].toDouble() > 0 && s["duration"].toDouble() <= 3600,
                "镜头时长不正确");
        for (const auto &aid : s["asset_ids"].toArray())
            require(!findObject(assets, aid.toString()).isEmpty(), "分镜资产不存在");
        if (!string(s, "storyboard").isEmpty())
            require(medium(string(s, "storyboard"), string(p, "id"))["kind"] == "image",
                    "分镜需使用实际图片");
    }
    QList<QPair<double, double>> videoRanges;
    for (const auto &v : p["timeline"].toArray()) {
        auto clip = v.toObject();
        auto track = string(clip, "track");
        require(tracks.contains(track), "时间轴轨道不正确");
        for (const auto &key : {"start", "in", "out"})
            require(finite(clip[key]), "片段入出点需为数值");
        double start = clip["start"].toDouble(), in = clip["in"].toDouble(), out = clip["out"].toDouble(),
               length = out - in;
        require(start >= 0 && in >= 0 && length > 0 && start + length <= 7200, "片段时间不正确");
        double volume = clip["volume"].toDouble(1);
        require(volume >= 0 && volume <= 1, "音量需在 0–1 之间");
        for (const auto &key : {"fadeIn", "fadeOut"}) {
            double f = clip[key].toDouble();
            require(f >= 0 && f <= length, "淡入淡出超过片段长度");
        }
        if (!string(clip, "shot_id").isEmpty())
            require(!findObject(shots, string(clip, "shot_id")).isEmpty(), "片段镜号不存在");
        if (track == "subtitle")
            require(clip["text"].isString(), "字幕缺少文字");
        else {
            auto m = medium(string(clip, "media_id"), string(p, "id"));
            require(m["duration"].isNull() || !m.contains("duration") ||
                        out <= m["duration"].toDouble() + .04,
                    "出点超过原片长度");
            require(m[track == "video" ? "video" : "audio"].toBool(), "媒体类型与轨道不匹配");
        }
        if (track == "video")
            videoRanges.append({start, start + length});
    }
    std::sort(videoRanges.begin(), videoRanges.end());
    double end = 0;
    for (const auto &range : videoRanges) {
        require(range.first >= end - .001, "画面轨道不能重叠");
        end = range.second;
    }
    for (const auto &v : p["reviews"].toArray()) {
        auto r = v.toObject();
        const bool filmObservation = string(r, "kind") == "film_semantic";
        const auto states = filmObservation ? QStringList{"observations_recorded", "needs_repair", "unverified", "stale"}
                                            : QStringList{"passed", "failed", "unverified"};
        require((filmObservation || reviewKinds.contains(string(r, "kind"))) && states.contains(string(r, "status")),
                "审查维度或状态不正确");
        if (!string(r, "media_id").isEmpty())
            medium(string(r, "media_id"), string(p, "id"));
        if (string(r, "status") != "unverified")
            require(!string(r, "evidence").trimmed().isEmpty(), "审查结论需要实际依据");
    }
}
Object Store::save(const QString &id, int revision, const Object &patch, const QString &note, bool agent,
                   const QString &draftKey, int draftRevision) {
    auto effectivePatch = patch;
    // Empty model-generated facts accompanying a stage save mean no new facts.
    // A facts-only deletion still reaches the protected user-decision checks.
    if (agent && patch.size() > 1 && patch["facts"].isArray() && patch["facts"].toArray().isEmpty()) effectivePatch.remove("facts");
    for (auto it = effectivePatch.begin(); it != effectivePatch.end(); ++it)
        require(fields.contains(it.key()), "不支持的项目字段 " + it.key());
    query("BEGIN IMMEDIATE");
    try {
        auto old = get(id);
        require(old["revision"].toInt() == revision, "项目已更新，请重新载入后保存");
        if (!pendingDirectionTrialCommit_.isEmpty()) {
            try { validateDirectionTrialCommit(old); pendingDirectionTrialCommit_ = {}; }
            catch (...) { pendingDirectionTrialCommit_ = {}; throw; }
        }
        Object draft;
        if (!draftKey.isEmpty()) {
            draft = setting(draftKey);
            require(draft["status"] == "draft" && draft["draft_revision"].toInt(-1) == draftRevision,
                    "暂存稿已更新，请重新读取后提交");
        }
        auto p = old;
        for (auto it = effectivePatch.begin(); it != effectivePatch.end(); ++it)
            p[it.key()] = it.value();
        effectivePatch = DirectionContract::normalizePatch(old, effectivePatch);
        if (effectivePatch.contains("shots")) p["shots"] = effectivePatch["shots"];
        if (pendingStoryboardModeDecision_.isEmpty()) ModelSelection::requireDesign(old, effectivePatch);
        const auto oldInputs = old.value("bible").toObject().value("production_inputs").toObject();
        const auto newInputs = p.value("bible").toObject().value("production_inputs").toObject();
        const bool storyboardChoiceChanged = oldInputs.value("storyboard_mode") != newInputs.value("storyboard_mode") ||
            oldInputs.value("storyboard_mode_decision") != newInputs.value("storyboard_mode_decision");
        if (storyboardChoiceChanged)
            require(!pendingStoryboardModeDecision_.isEmpty() && newInputs.value("storyboard_mode_decision").toObject() == pendingStoryboardModeDecision_ &&
                newInputs.value("storyboard_mode") == pendingStoryboardModeDecision_.value("mode"),
                "分镜控制方式需要用户在项目设置明确确认，文字导演不能修改该选择");
        if (agent)
            require(old["bible"].toObject()["video_model_selection"] == p["bible"].toObject()["video_model_selection"],
                    "模型选择请使用 select_video_model，并引用用户决定");
        const auto previousSpec = old["spec"].toObject(), currentSpec = p["spec"].toObject();
        const bool formatChanged = previousSpec["width"] != currentSpec["width"] ||
                                   previousSpec["height"] != currentSpec["height"] ||
                                   previousSpec["fps"] != currentSpec["fps"];
        if (agent) {
            require(!patch.contains("reviews"), "文字 Agent 无法代签声画审阅");
            for (const auto &v : old["facts"].toArray())
                if (v.toObject()["kind"] == "confirmed_decision")
                    require(p["facts"].toArray().contains(v), "用户决定不可由 Agent 删除或改写");
            for (const auto &v : p["facts"].toArray())
                if (v.toObject()["kind"] == "confirmed_decision")
                    require(old["facts"].toArray().contains(v) ||
                                (!v.toObject()["source_job_id"].toString().isEmpty() &&
                                 !v.toObject()["quote"].toString().isEmpty()),
                            "记录用户决定时需填写 source_job_id 和用户原话 quote");
            for (const auto &value : p["assets"].toArray()) {
                const auto asset = value.toObject(), before = findObject(old["assets"].toArray(), asset["id"].toString());
                const bool selected = asset["adopted"] != before["adopted"] && !asset["adopted"].toString().isEmpty();
                const bool selectionChanged = asset["selection"] != before["selection"];
                if (selectionChanged) require(asset["selection"].toObject()["actor"] == "director", "文字Agent无法伪造用户资产选用记录");
                if (selected || selectionChanged) {
                    const auto version = findObject(asset["versions"].toArray(), asset["adopted"].toString());
                    require(!version.isEmpty(), "采用资产需有效候选版本");
                    AssetReview::requirePassed(*this, p, asset, medium(version["media_id"].toString(), id));
                }
            }
            for (const auto &v : p["shots"].toArray()) {
                auto s = v.toObject(), before = findObject(old["shots"].toArray(), string(s, "id"));
                require(s["imageReview"].toString().isEmpty() || s["imageReview"] == before["imageReview"],
                        "文字 Agent 无法代签分镜图核验");
            }
        }
        for (const auto &v : old["assets"].toArray()) {
            auto a = v.toObject(), after = findObject(p["assets"].toArray(), string(a, "id"));
            if (!after.isEmpty())
                for (const auto &version : a["versions"].toArray())
                    require(after["versions"].toArray().contains(version),
                            "原始素材版本需要保留，请追加新版本");
        }
        Array shots;
        for (const auto &v : p["shots"].toArray()) {
            auto s = v.toObject(), before = findObject(old["shots"].toArray(), string(s, "id"));
            if (!before.isEmpty() && s.value("imageReview") == before.value("imageReview") &&
                (formatChanged || shotBasis(p, s) != shotBasis(old, before)))
                s["imageReview"] = "";
            if (!before.isEmpty() && (formatChanged || shotBasis(p, s) != shotBasis(old, before))) {
                s.remove("wan_prompt");
                s.remove("wan_prompt_basis");
                s.remove("video_prompt");
                s.remove("video_prompt_basis");
                s.remove("video_prompt_selection_id");
                s.remove("video_prompt_rule_proof");
            }
            shots.append(s);
        }
        p["shots"] = shots;
        p["revision"] = revision + 1;
        Array reviews;
        for (const auto &v : p["reviews"].toArray()) {
            auto r = v.toObject();
            if (findObject(old["reviews"].toArray(), string(r, "id")) != r) {
                r["contextHash"] = contextHash(p);
                r["revision"] = revision;
            }
            reviews.append(r);
        }
        p["reviews"] = reviews;
        validate(p);
        query("UPDATE projects SET body=?,revision=?,updated=? WHERE id=? AND revision=?",
              {json(p), revision + 1, nowSeconds(), id, revision});
        query("INSERT INTO history VALUES(?,?,?,?,?)",
              {id, revision + 1, json(p), note.left(200), nowSeconds()});
        if (!draftKey.isEmpty()) {
            draft["status"] = "committed";
            draft["committed_revision"] = p["revision"];
            setSetting(draftKey, draft);
        }
        if (storyboardChoiceChanged)
            setSetting("storyboard-mode-decision/" + id + "/" + pendingStoryboardModeDecision_.value("id").toString(), pendingStoryboardModeDecision_);
        require(db_.commit(), "项目保存提交失败");
        return p;
    } catch (...) {
        db_.rollback();
        throw;
    }
}
Object Store::directionDraft(const QString &project, const QString &draftId) const {
    require(QRegularExpression("^[A-Za-z0-9_-]{1,80}$").match(draftId).hasMatch(), "暂存稿编号无效");
    get(project);
    return setting("direction-draft/" + project + "/" + draftId);
}
Object Store::stageDirection(const QString &project, const QString &draftId, int projectRevision,
                             int draftRevision, const Object &patch, const Object &expectedCounts,
                             double expectedDuration, const QString &note) {
    require(!patch.isEmpty(), "请提供本批次的阶段内容");
    const QStringList arrays{"facts", "scenes", "shots", "timeline"};
    for (auto it = expectedCounts.begin(); it != expectedCounts.end(); ++it)
        require(arrays.contains(it.key()) && finite(it.value()) && it.value().toDouble() >= 0 &&
                    it.value().toDouble() == it.value().toInt(), "暂存稿预期数量无效");
    require(expectedDuration == 0 || (std::isfinite(expectedDuration) && expectedDuration > 0),
            "暂存稿预期时长无效");
    directionDraft(project, draftId);
    query("BEGIN IMMEDIATE");
    try {
        const auto current = get(project);
        require(projectRevision >= 1, "stage_direction 需要项目 revision，请先读取当前项目");
        const auto requestedRevision = projectRevision;
        if (current["revision"].toInt() != projectRevision)
            require(canRebaseDirection(getRevision(project, projectRevision), current), "项目设计已更新，请核对当前项目后建立新暂存稿");
        projectRevision = current["revision"].toInt();
        auto effectivePatch = patch;
        if (patch.contains("bible")) {
            auto merged = current["bible"].toObject();
            const auto changes = patch["bible"].toObject();
            for (auto it = changes.begin(); it != changes.end(); ++it) merged[it.key()] = it.value();
            effectivePatch["bible"] = merged;
        }
        ModelSelection::requireDesign(current, effectivePatch);
        if (effectivePatch.contains("bible")) {
            const auto beforeInputs = current.value("bible").toObject().value("production_inputs").toObject();
            const auto afterInputs = effectivePatch.value("bible").toObject().value("production_inputs").toObject();
            require(beforeInputs.value("storyboard_mode") == afterInputs.value("storyboard_mode") &&
                    beforeInputs.value("storyboard_mode_decision") == afterInputs.value("storyboard_mode_decision"),
                    "暂存稿不能修改用户分镜控制方式，请在项目设置确认");
        }
        require(!patch["bible"].toObject().contains("video_model_selection"), "暂存稿不能修改模型选择，请使用 select_video_model");
        const auto key = "direction-draft/" + project + "/" + draftId;
        auto draft = setting(key);
        const auto requestHash = digest(Object{{"revision", requestedRevision}, {"draft_revision", draftRevision},
            {"patch", patch}, {"expected_counts", expectedCounts}, {"expected_duration", expectedDuration}, {"note", note}});
        if (draft.value("draft_revision").toInt() == draftRevision + 1 && draft.value("last_request_hash") == requestHash) {
            require(db_.commit(), "暂存稿读取提交失败");
            return draft;
        }
        if (draft.isEmpty()) {
            require(draftRevision == 0, "首次暂存使用 draft_revision=0");
            draft = {{"draft_id", draftId}, {"base_revision", projectRevision}, {"draft_revision", 0},
                     {"status", "draft"}, {"patch", Object{}}};
        }
        require(draft["status"] == "draft" && draft["draft_revision"].toInt(-1) == draftRevision,
                "暂存稿版本冲突，请读取后继续");
        if (draft["base_revision"] != projectRevision)
            require(canRebaseDirection(getRevision(project, draft["base_revision"].toInt()), current),
                    "暂存稿期间项目设计已更新，请核对后继续");
        draft["base_revision"] = projectRevision;
        auto staged = draft["patch"].toObject();
        for (auto it = patch.begin(); it != patch.end(); ++it) {
            require(arrays.contains(it.key()) || it.key() == "analysis" || it.key() == "bible",
                    "暂存字段不支持 " + it.key());
            if (arrays.contains(it.key())) {
                require(it.value().isArray(), it.key() + " 需为列表");
                auto items = staged[it.key()].toArray();
                QSet<QString> incomingIds;
                for (const auto &value : it.value().toArray()) {
                    const auto item = value.toObject();
                    const auto itemId = item["id"].toString();
                    require(value.isObject() && !itemId.isEmpty() && !incomingIds.contains(itemId),
                            "本批暂存条目需有唯一 id");
                    incomingIds.insert(itemId);
                    int index = -1;
                    for (int i = 0; i < items.size(); ++i)
                        if (items[i].toObject()["id"] == itemId) { index = i; break; }
                    auto merged = index < 0 ? findObject(current[it.key()].toArray(), itemId)
                                            : items[index].toObject();
                    if (it.key() == "shots") merged = DirectionContract::mergeShot(merged, item);
                    else for (auto field = item.begin(); field != item.end(); ++field) merged[field.key()] = field.value();
                    if (index < 0) items.append(merged);
                    else items[index] = merged;
                }
                staged[it.key()] = items;
            } else {
                require(it.value().isObject(), it.key() + " 需为对象");
                auto merged = staged[it.key()].toObject();
                const auto incoming = it.value().toObject();
                for (auto field = incoming.begin(); field != incoming.end(); ++field) merged[field.key()] = field.value();
                staged[it.key()] = merged;
            }
        }
        staged = DirectionContract::normalizePatch(current, staged);
        auto counts = draft["expected_counts"].toObject();
        for (auto it = expectedCounts.begin(); it != expectedCounts.end(); ++it) {
            require(!counts.contains(it.key()) || counts[it.key()] == it.value(),
                    QString("%1 预期数量已登记为 %2，本次为 %3，请使用新暂存稿修改目标")
                        .arg(it.key()).arg(counts.value(it.key()).toInt()).arg(it.value().toInt()));
            counts[it.key()] = it.value();
        }
        if (expectedDuration > 0) {
            require(draft["expected_duration"].toDouble() == 0 ||
                        draft["expected_duration"].toDouble() == expectedDuration, "预期时长已登记，请使用新暂存稿修改目标");
            draft["expected_duration"] = expectedDuration;
        }
        draft["patch"] = staged;
        draft["expected_counts"] = counts;
        draft["draft_revision"] = draftRevision + 1;
        draft["note"] = note.isEmpty() ? draft["note"].toString("提交导演阶段暂存稿") : note;
        draft["last_request_hash"] = requestHash;
        require(json(draft).size() <= 4 * 1024 * 1024, "导演暂存稿超过 4 MB");
        setSetting(key, draft);
        require(db_.commit(), "暂存稿保存提交失败");
        return draft;
    } catch (...) {
        db_.rollback();
        throw;
    }
}
Object Store::commitDirection(const QString &project, const QString &draftId, int draftRevision) {
    const auto draft = directionDraft(project, draftId);
    require(!draft.isEmpty() && draft["draft_revision"].toInt(-1) == draftRevision, "暂存稿版本冲突，请读取后提交");
    if (draft["status"] == "committed") return get(project);
    auto patch = draft["patch"].toObject();
    const auto counts = draft["expected_counts"].toObject();
    for (auto it = counts.begin(); it != counts.end(); ++it)
        require(patch.contains(it.key()) && patch[it.key()].toArray().size() == it.value().toInt(),
                QString("%1 暂存数量 %2 / %3，继续 stage_direction 补齐后提交").arg(it.key())
                    .arg(patch[it.key()].toArray().size()).arg(it.value().toInt()));
    const auto duration = draft["expected_duration"].toDouble();
    if (duration > 0) {
        double actual = 0;
        QStringList missingDurations;
        for (const auto &value : patch["shots"].toArray()) {
            const auto shot = value.toObject();
            if (!finite(shot["duration"]) || shot["duration"].toDouble() <= 0)
                missingDurations.append(shot["id"].toString());
            actual += shot["duration"].toDouble();
        }
        require(missingDurations.isEmpty(), "暂存镜头缺少有效 duration，请按镜号补齐 " + missingDurations.join("、"));
        const bool planned = patch.value("bible").toObject()["edit_plan"].toObject()["schema"] == "direction-edit-plan/1";
        if (planned) actual = DirectionDesign::plannedDuration(patch);
        require(planned ? qAbs(actual - duration) <= .001 : qAbs(actual - duration) < .0001,
            QString("暂存声画总长 %1 秒，预期 %2 秒").arg(actual).arg(duration));
    }
    const auto current = get(project);
    if (current["revision"] != draft["base_revision"])
        require(canRebaseDirection(getRevision(project, draft["base_revision"].toInt()), current),
                "暂存稿期间项目设计已更新，请核对后重新提交");
    if (patch.contains("facts")) {
        require(patch["facts"].isArray(), "facts需为按id合并的列表");
        auto items = current["facts"].toArray();
        QHash<QString, int> positions;
        for (int index = 0; index < items.size(); ++index) positions.insert(items[index].toObject()["id"].toString(), index);
        QSet<QString> incomingIds;
        for (const auto &value : patch["facts"].toArray()) {
            const auto incoming = value.toObject();
            const auto factId = incoming["id"].toString();
            require(value.isObject() && !factId.trimmed().isEmpty(), "facts每项需有明确的id");
            require(!incomingIds.contains(factId), "facts本批重复id，请合并为一项后保存 · " + factId);
            incomingIds.insert(factId);
            const auto index = positions.value(factId, -1);
            auto merged = index < 0 ? Object{} : items[index].toObject();
            for (auto field = incoming.begin(); field != incoming.end(); ++field) merged[field.key()] = field.value();
            if (index < 0) { positions.insert(factId, items.size()); items.append(merged); }
            else items[index] = merged;
        }
        patch["facts"] = items;
    }
    for (const auto field : {"analysis", "bible"}) if (patch.contains(field)) {
        auto merged = current[field].toObject();
        const auto changes = patch[field].toObject();
        for (auto it = changes.begin(); it != changes.end(); ++it) merged[it.key()] = it.value();
        patch[field] = merged;
    }
    const auto planContract = patch.value("bible").toObject()["direction_plan_contract"].toObject();
    if (planContract["schema"] == "direction-production-plan/1" && planContract["complete"] == true) {
        auto proposed = current;
        for (auto field = patch.begin(); field != patch.end(); ++field) proposed[field.key()] = field.value();
        const auto issues = DirectionDesign::productionIssues(proposed);
        require(issues.isEmpty(), "完整制作计划尚未成立 · " + issues.join("；"));
        const auto target = planContract["target_duration"].toDouble();
        require(target <= 0 || qAbs(DirectionDesign::plannedDuration(proposed) - target) <= .001, "完整声画计划总钟与既定交付时长不一致");
        patch["shots"] = DirectionDesign::orderedShots(proposed);
    }
    return save(project, current["revision"].toInt(), patch, draft["note"].toString(), true,
                "direction-draft/" + project + "/" + draftId, draftRevision);
}
Array Store::history(const QString &id) const {
    Array result;
    auto q = query(
        "SELECT revision,note,created FROM history WHERE project=? ORDER BY revision DESC LIMIT 200", {id});
    while (q.next())
        result.append(Object{{"revision", q.value(0).toInt()},
                             {"note", q.value(1).toString()},
                             {"created", q.value(2).toDouble()}});
    return result;
}
bool Store::timelineOnlyAutoAssembled(const QString &id, const Array &current) const {
    auto revisions = query("SELECT note,body FROM history WHERE project=? ORDER BY revision", {id});
    Array previous;
    while (revisions.next()) {
        const auto doc = QJsonDocument::fromJson(revisions.value(1).toByteArray());
        if (!doc.isObject() || !doc.object()["timeline"].isArray()) return false;
        const auto timeline = doc.object()["timeline"].toArray();
        if (timeline != previous && revisions.value(0).toString() != "按镜序粗搭时间线") return false;
        previous = timeline;
    }
    return previous == current;
}
Object Store::restore(const QString &id, int current, int target) {
    auto q = query("SELECT body FROM history WHERE project=? AND revision=?", {id, target});
    require(q.next(), "历史版本不存在");
    auto old = QJsonDocument::fromJson(q.value(0).toByteArray()).object(), present = get(id);
    Array assets;
    for (const auto &v : old["assets"].toArray()) {
        auto a = v.toObject(), existing = findObject(present["assets"].toArray(), string(a, "id"));
        auto versions = a["versions"].toArray();
        for (const auto &version : existing["versions"].toArray())
            if (findObject(versions, version.toObject()["id"].toString()).isEmpty())
                versions.append(version);
        a["versions"] = versions;
        assets.append(a);
    }
    old["assets"] = assets;
    Object patch;
    for (const auto &key : fields)
        patch[key] = old[key];
    return save(id, current, patch, QString("恢复版本 %1").arg(target));
}
Array Store::media(const QString &project) const {
    Array result;
    auto q = query("SELECT body FROM media WHERE project=?", {project});
    while (q.next())
        result.append(QJsonDocument::fromJson(q.value(0).toByteArray()).object());
    return result;
}
Object Store::medium(const QString &id, const QString &project) const {
    auto q = query("SELECT project,body FROM media WHERE id=?", {id});
    require(q.next(), "媒体不存在 " + id);
    require(project.isEmpty() || q.value(0).toString() == project, "媒体不属于当前项目");
    return QJsonDocument::fromJson(q.value(1).toByteArray()).object();
}
Object Store::addImageCandidate(const QString &project, Object &asset, const QString &mediaId,
                                const QString &expectedSha256) const {
    const auto image = medium(mediaId, project);
    const auto hash = image.value("sha256").toString();
    require(image.value("kind") == "image" && !hash.isEmpty() &&
        (expectedSha256.isEmpty() || hash == expectedSha256) &&
        QString::fromLatin1(QCryptographicHash::hash(readBytes(mediaPath(mediaId, project)),
            QCryptographicHash::Sha256).toHex()) == hash, "参考图片与项目内原件不一致");
    auto versions = asset.value("versions").toArray();
    for (const auto &value : versions) {
        const auto version = value.toObject();
        if (version.value("media_id") == mediaId) return version;
    }
    const Object version{{"id", uid("version")}, {"media_id", mediaId},
        {"label", image.value("name")}, {"source_kind", "imported_reference"}};
    versions.append(version);
    asset["versions"] = versions;
    return version;
}
QString Store::mediaPath(const QString &id, const QString &project) const {
    return localMediaPath(medium(id, project));
}
QString Store::localMediaPath(const Object &storedMedium) const {
    const auto path = directory_ + "/media/" + validFile(storedMedium["file"].toString());
    const QFileInfo info(path);
    require(info.isFile() && info.size() > 0, "原始媒体文件缺失");
    return path;
}
bool Store::canPreviewFile(const QString &file) {
    static const QStringList mediaFormats{"mp4", "mov", "mkv", "webm", "png", "jpg", "jpeg", "webp", "wav", "mp3", "m4a", "ogg", "flac"};
    return Documents::supported(file) || mediaFormats.contains(QFileInfo(file).suffix().toLower());
}
Object Store::ingest(const QString &project, const QString &file, const Object &metadata) {
    get(project);
    const auto size = QFileInfo(file).size();
    require(size > 0 && size <= 256 * 1024 * 1024, "单个媒体需在 256 MB 以内");
    const bool genericFile = metadata.value("kind") == "file";
    const auto suffix = genericFile ? QString("bin") : QFileInfo(file).suffix().toLower();
    require(genericFile || canPreviewFile(file), "不支持的媒体文件格式");
    auto bytes = readBytes(file);
    auto sha = QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex());
    auto name = sha + "." + suffix;
    if (!QFileInfo::exists(directory_ + "/media/" + name))
        writeBytes(directory_ + "/media/" + name, bytes);
    auto m = metadata;
    m["id"] = uid("media");
    m["project"] = project;
    m["name"] = metadata["name"].toString(QFileInfo(file).fileName());
    m["sha256"] = sha;
    m["file"] = name;
    m["bytes"] = size;
    m["created"] = nowSeconds();
    query("INSERT INTO media VALUES(?,?,?)", {string(m, "id"), project, json(m)});
    return m;
}
void Store::setMediaSource(const QString &id, const QString &project, const QString &source) {
    QUrl url(source);
    require(source.isEmpty() ||
                (url.scheme() == "https" && !url.host().isEmpty() && url.userInfo().isEmpty()),
            "来源地址需为有效的 HTTPS URL");
    auto m = medium(id, project);
    m["source_url"] = source;
    query("UPDATE media SET body=? WHERE id=? AND project=?", {json(m), id, project});
}
bool Store::storyboardImagesPaused() const {
    return setting("storyboard-image-policy").value("paused").toBool(true);
}
Object Store::storyboardImagePolicy() const {
    auto policy = setting("storyboard-image-policy");
    const bool paused = policy.value("paused").toBool(true);
    policy["schema"] = "director-storyboard-image-policy/1";
    policy["paused"] = paused;
    if (policy.value("source").toString().isEmpty()) policy["source"] = "application_default";
    policy["scope"] = "application";
    policy["label"] = paused ? "分镜制图已暂停" : "分镜制图已启用";
    policy["message"] = paused
        ? "当前应用暂停分镜图设计与排产。完整文字分镜、人物道具场景资产核验、声音与视频制作继续。历史分镜可查看和恢复。"
        : "分镜制图已启用，按各项目已保存的分镜控制方式执行。";
    return policy;
}
void Store::setStoryboardImagesPaused(bool paused, const QString &reason) {
    require(!reason.trimmed().isEmpty() && reason.size() <= 2000, "请记录分镜制图策略依据，最多2000字");
    const auto current = setting("storyboard-image-policy");
    if (current.value("paused").isBool() && current.value("paused").toBool() == paused) return;
    setSetting("storyboard-image-policy", {{"schema", "director-storyboard-image-policy/1"},
        {"paused", paused}, {"scope", "application"}, {"source", "application_setting"},
        {"reason", reason.trimmed()}, {"at", nowSeconds()}});
}
void Store::requireStoryboardImageProduction() const {
    require(!storyboardImagesPaused(), "当前应用已暂停分镜图设计与排产，请继续完整文字分镜与已授权的资产、声音和视频制作");
}
Object Store::storyboardInputState(const Object &project) const {
    const auto inputs = project.value("bible").toObject().value("production_inputs").toObject();
    const auto requested = inputs.value("storyboard_mode").toString("required");
    const auto decision = inputs.value("storyboard_mode_decision").toObject();
    const auto key = "storyboard-mode-decision/" + project.value("id").toString() + "/" + decision.value("id").toString();
    const bool confirmed = !decision.value("id").toString().isEmpty() && decision.value("project_id") == project.value("id") &&
        decision.value("mode") == requested && QStringList{"user_ui", "delegated_test_operator"}.contains(decision.value("actor").toString()) &&
        !decision.value("reason").toString().trimmed().isEmpty() && setting(key) == decision;
    const auto projectMode = confirmed && requested == "prompt_only" ? QString("prompt_only") : QString("required");
    const auto imagePolicy = storyboardImagePolicy();
    const bool paused = imagePolicy.value("paused").toBool();
    const auto effectiveMode = paused ? QString("prompt_only") : projectMode;
    Object result{{"mode", effectiveMode}, {"project_mode", projectMode},
        {"requested_mode", requested}, {"confirmed", confirmed},
        {"label", paused ? "文字分镜 · 制图暂停" : projectMode == "prompt_only" ? "提示词控制" : "图文分镜"},
        {"requires_storyboard_image", effectiveMode == "required"}, {"image_policy", imagePolicy}};
    if (!decision.isEmpty()) result["decision"] = decision;
    if (paused) result["message"] = imagePolicy.value("message");
    else if (requested == "prompt_only" && !confirmed) result["message"] = "提示词控制选择缺少本机真实确认来源，请在项目设置重新确认";
    return result;
}
Object Store::setStoryboardMode(const QString &project, int revision, const QString &mode,
                                const QString &reason, StoryboardModeActor actor) {
    require(QStringList{"required", "prompt_only"}.contains(mode), "分镜控制方式需为required或prompt_only");
    require(!reason.trimmed().isEmpty() && reason.size() <= 2000, "请记录本次分镜控制选择依据，最多2000字");
    const auto current = get(project);
    require(current.value("revision").toInt() == revision, "项目已更新，请重新查看后确认分镜控制方式");
    const auto state = storyboardInputState(current);
    if (state.value("confirmed").toBool() && state.value("project_mode") == mode) return current;
    auto bible = current.value("bible").toObject(); auto inputs = bible.value("production_inputs").toObject();
    Object decision{{"id", uid("input_decision")}, {"project_id", project}, {"mode", mode},
        {"actor", actor == StoryboardModeActor::UserInterface ? "user_ui" : "delegated_test_operator"},
        {"reason", reason.trimmed()}, {"at", nowSeconds()}};
    if (actor == StoryboardModeActor::DelegatedTestOperator) decision["operator"] = "codex";
    inputs["storyboard_mode"] = mode; inputs["storyboard_mode_decision"] = decision; bible["production_inputs"] = inputs;
    pendingStoryboardModeDecision_ = decision;
    try {
        const auto saved = save(project, revision, {{"bible", bible}}, "用户确认分镜控制方式");
        pendingStoryboardModeDecision_ = {};
        return saved;
    } catch (...) { pendingStoryboardModeDecision_ = {}; throw; }
}
Object Store::compile(const QString &project, const QString &shot) const {
    auto p = get(project), s = findObject(p["shots"].toArray(), shot);
    require(!s.isEmpty(), "镜头不存在");
    Array missing, refs;
    const auto selection = ModelSelection::state(p);
    if (selection["status"] != "selected") missing.append("设计阶段制作模型选择");
    const auto prompt = selection["family"] == "wan3" ? string(s, "wan_prompt") : string(s, "video_prompt");
    if (selection["family"] == "wan3" && prompt.trimmed().isEmpty()) missing.append("当前 Wan3 设计对应的实际生成正文（使用 save_video_prompt 按规则保存）");
    const bool promptOnly = storyboardInputState(p).value("mode") == "prompt_only";
    auto design = p;
    design["shots"] = Array{s};
    const auto nativeIssues = DirectionContract::issues(design, promptOnly ? "video_prompt_only" : QString{});
    for (const auto &issue : nativeIssues) missing.append(issue.toObject()["observed"]);
    if (selection["family"] == "sd2.5" &&
        (prompt.isEmpty() || s["video_prompt_family"] != selection["family"] || s["video_prompt_basis"] != digest(shotBasis(p, s)) ||
         s["video_prompt_selection_id"] != selection["selection_id"])) missing.append("当前 SD2.5 设计对应的生成正文");
    QList<QPair<QString, QString>> required = {{"intent", "观看任务"},
                                                     {"action", "动作与共同时间"},
                                                     {"camera", "摄影执行"},
                                                     {"sound", "声音设计"},
                                                     {"continuity", "接续"}};
    if (!promptOnly) required.append({{"storyboard", "几何分镜图"}, {"imageReview", "图文一致性核验依据"}});
    for (const auto &pair : required)
        if (s[pair.first].toString().trimmed().isEmpty())
            missing.append(pair.second);
    if (!promptOnly && !string(s, "storyboard").isEmpty()) {
        const auto review = storyboardReview(p, s, medium(string(s, "storyboard"), project));
        if (review.contains("id") && review["status"] != "passed") missing.append("分镜自动审查待完成或需返修");
        if (review.contains("id") && review["status"] == "passed") {
            const auto bytes = readBytes(mediaPath(string(s, "storyboard"), project));
            if (QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex()) != review["media_sha256"])
                missing.append("分镜图片文件已改变，请重新审查");
        }
    }
    for (const auto &aid : s["asset_ids"].toArray()) {
        auto a = findObject(p["assets"].toArray(), aid.toString());
        auto version = findObject(a["versions"].toArray(), string(a, "adopted"));
        if (version.isEmpty())
            missing.append("资产定稿 · " + string(a, "title"));
        else
            refs.append(Object{{"role", a["kind"]},
                               {"asset_id", aid},
                               {"media", medium(string(version, "media_id"), project)}});
    }
    if (!promptOnly && !string(s, "storyboard").isEmpty())
        refs.append(Object{{"role", "geometry"}, {"media", medium(string(s, "storyboard"), project)}});
    Object plan{
        {"schema", "director-generation-plan/1"},
        {"project_id", project},
        {"revision", p["revision"]},
        {"shot_ids", Array{shot}},
        {"duration", s["duration"]},
        {"references", refs},
        {"missing", missing},
        {"status", missing.isEmpty() ? "prepared" : "draft"},
        {"input_ready", missing.isEmpty()},
        {"readiness_scope", "structure_and_prompt_only"},
        {"native_contract_issues", nativeIssues},
        {"next_actions", DirectionContract::nextActions(design, promptOnly ? "video_prompt_only" : QString{})},
        {"prompt", prompt},
        {"video_model_selection", selection},
        {"protected_rule_proof", s["video_prompt_rule_proof"]},
        {"source_request", Object{{"shot", s},
                                  {"bible", p["bible"]},
                                  {"scene", findObject(p["scenes"].toArray(), string(s, "scene_id"))}}}};
    plan["basis"] = digest(shotBasis(p, s));
    plan["direction_review"] = DirectionReview::state(p, Array{shot});
    plan["sha256"] = digest(plan);
    return plan;
}
Object Store::assembleCut(const QString &project) {
    auto p = get(project);
    if (EditPlan::enabled(p)) return EditPlan::assemble(*this, project);
    Array clips, missing;
    double cursor = 0;
    for (const auto &v : p["shots"].toArray()) {
        auto s = v.toObject();
        Object a;
        for (const auto &x : p["assets"].toArray())
            if (x.toObject()["shot_id"] == s["id"] && !x.toObject()["adopted"].toString().isEmpty()) {
                a = x.toObject();
                break;
            }
        auto version = findObject(a["versions"].toArray(), string(a, "adopted"));
        if (version.isEmpty()) {
            missing.append(s["id"]);
            continue;
        }
        auto m = medium(string(version, "media_id"), project);
        if (!m["video"].toBool()) {
            missing.append(s["id"]);
            continue;
        }
        double length = s["duration"].toDouble();
        if (m["duration"].isDouble())
            length = qMin(length, m["duration"].toDouble());
        clips.append(Object{{"id", uid("clip")},
                            {"title", s["title"]},
                            {"shot_id", s["id"]},
                            {"media_id", m["id"]},
                            {"track", "video"},
                            {"start", cursor},
                            {"in", 0},
                            {"out", length},
                            {"volume", 1}});
        cursor += length;
    }
    require(!clips.isEmpty(), "先为原片资产选择采用版本并关联镜号");
    for (const auto &v : p["timeline"].toArray())
        if (v.toObject()["track"] != "video")
            clips.append(v);
    return {{"project", save(project, p["revision"].toInt(), {{"timeline", clips}}, "按采用原片组接粗剪")},
            {"missing_shots", missing}};
}
Object Store::enqueue(const QString &project, const QString &kind, const Object &payload,
                      const QString &originAgentJob) {
    get(project);
    const auto inputPlan = payload.value("plan").toObject();
    if (kind == "generation" && (inputPlan.value("purpose") == "storyboard" || inputPlan.value("storyboard_image").toBool()))
        requireStoryboardImageProduction();
    Object j{{"id", uid("job")},   {"project", project}, {"kind", kind},           {"status", "queued"},
             {"payload", payload}, {"events", Array{}},  {"created", nowSeconds()}};
    j["queued_at"] = j.value("created");
    if (!originAgentJob.isEmpty()) j["origin_agent_job"] = originAgentJob;
    if (kind == "generation" || kind == "storyboard-review") {
        query("BEGIN IMMEDIATE");
        try {
            const auto plan = payload["plan"].toObject();
            for (const auto &value : jobs(project)) {
                const auto old = value.toObject(), oldPlan = old["payload"].toObject()["plan"].toObject();
                if (kind == "storyboard-review" && old["kind"] == kind && old["payload"] == payload &&
                    QStringList{"queued", "running", "unknown"}.contains(old["status"].toString())) {
                    require(db_.commit(), "审查任务复用提交失败");
                    return old;
                }
                const bool sameTarget = kind == "generation" && old["kind"] == kind &&
                    !plan["target_id"].toString().isEmpty() &&
                    oldPlan["target_id"] == plan["target_id"] && oldPlan["purpose"] == plan["purpose"];
                if (!sameTarget) continue;
                const bool sameRequest = !originAgentJob.isEmpty() && old["origin_agent_job"] == originAgentJob;
                const bool directVideo = plan["video_submission_mode"] == "direct";
                const bool active = QStringList{"queued", "running", "unknown"}.contains(old["status"].toString());
                if (!active && !(directVideo && sameRequest && old["status"] == "succeeded")) continue;
                const auto owner = payload["protected_media"].toObject()["account_id"].toString();
                const auto oldOwner = old["payload"].toObject()["protected_media"].toObject()["account_id"].toString();
                require(sameRequest || (directVideo && !owner.isEmpty() && oldOwner == owner),
                        "该目标已有活动或待核对的生成任务");
                require(db_.commit(), "生成原任务复用提交失败");
                return old;
            }
            if (kind == "generation") DirectionTrial::bindGeneration(*this, j);
            putJob(j);
            require(db_.commit(), "生成任务入队提交失败");
        } catch (...) {
            db_.rollback();
            throw;
        }
    } else
        putJob(j);
    return j;
}
void Store::putJob(const Object &j) {
    query("INSERT INTO jobs VALUES(?,?,?,?,?,?) ON CONFLICT(id) DO UPDATE SET "
          "status=excluded.status,body=excluded.body,updated=excluded.updated",
          {string(j, "id"), string(j, "project"), string(j, "kind"), string(j, "status"), Access::protect(json(j)),
           nowSeconds()});
}
bool Store::compareSetJob(const Object &expected, const Object &replacement, const std::function<bool()> &validate) {
    require(expected["id"] == replacement["id"] && expected["project"] == replacement["project"] && expected["kind"] == replacement["kind"], "任务关系不能在比较更新时改变");
    query("BEGIN IMMEDIATE");
    try {
        if (job(expected["id"].toString()) != expected || (validate && !validate())) { require(db_.commit(), "任务比较读取提交失败"); return false; }
        putJob(replacement); require(db_.commit(), "任务比较更新提交失败"); return true;
    } catch (...) { db_.rollback(); throw; }
}
Array Store::jobs(const QString &project) const {
    auto q = project.isEmpty()
                 ? query("SELECT body FROM jobs ORDER BY updated DESC")
                 : query("SELECT body FROM jobs WHERE project=? ORDER BY updated DESC", {project});
    Array result;
    while (q.next())
        result.append(protectedObject(q.value(0).toByteArray()));
    return result;
}
Array Store::recentReportJobs(const QString &project) const {
    Array result;
    if (project.isEmpty()) return result;
    auto rows = query("SELECT body FROM jobs WHERE project=? ORDER BY updated DESC, rowid DESC LIMIT 24", {project});
    while (rows.next()) result.append(protectedObject(rows.value(0).toByteArray()));
    return result;
}
Object Store::job(const QString &id) const {
    auto q = query("SELECT body FROM jobs WHERE id=?", {id});
    require(q.next(), "任务不存在");
    return protectedObject(q.value(0).toByteArray());
}
Array Store::queuedJobs() const {
    auto q = query("SELECT body FROM jobs WHERE status='queued' ORDER BY updated DESC");
    QList<Object> ordered;
    while (q.next())
        ordered.append(protectedObject(q.value(0).toByteArray()));
    std::stable_sort(ordered.begin(), ordered.end(), [](const Object &first, const Object &second) {
        return first["queued_at"].toDouble(first["created"].toDouble()) > second["queued_at"].toDouble(second["created"].toDouble());
    });
    Array result;
    for (const auto &job : ordered) result.append(job);
    return result;
}
QString Store::changeToken() const {
    auto version = query("PRAGMA data_version");
    version.next();
    auto changes = query("SELECT total_changes()");
    changes.next();
    return version.value(0).toString() + "/" + changes.value(0).toString();
}
void Store::recoverJobs() {
    const auto session = setting("canvas-session");
    const auto owner = session["account_id"];
    for (const auto &v : jobs()) {
        auto j = v.toObject();
        const auto protectedMedia = j["payload"].toObject()["protected_media"].toObject();
        const auto mediaOwner = j["protected_media_account_id"].toString(protectedMedia["account_id"].toString());
        const bool ownProtectedMedia = j["kind"] == "generation" && !owner.toString().isEmpty() &&
            !protectedMedia.isEmpty() && owner == mediaOwner;
        const bool resumeProtected = ownProtectedMedia && !session["identity_epoch"].toString().isEmpty() && j["protected_media_attempted"].toBool() &&
            !j["external_id"].toString().isEmpty() && j["external_id"] == protectedMedia["request_id"];
        if (ownProtectedMedia && (j["status"] == "unknown" || j["status"] == "running") &&
            ProtectedMedia::hasFinalFailure(j)) {
            j["status"] = "failed";
            j["error"] = ProtectedMedia::failureMessage(j);
            if (!j.contains("finished")) j["finished"] = nowSeconds();
            putJob(j);
            continue;
        }
        if (resumeProtected && j["status"] == "unknown") {
            const auto receipt = j["protected_media_receipt"].toObject();
            const auto request = j["protected_media_request"].toObject();
            const auto stop = setting("explicit-stop/" + j["id"].toString());
            const bool stopped = stop["source"] == "user" && stop["started"] == j["started"];
            const bool accepted = request["request_id"] == protectedMedia["request_id"] && request["project_id"] == j["project"] &&
                receipt["request_id"] == protectedMedia["request_id"] &&
                QStringList{"queued", "running", "completed"}.contains(receipt["status"].toString());
            if (stopped || (!accepted && !j["resume_media_after_close"].toBool())) continue;
            j["status"] = "queued";
            j["queued_at"] = nowSeconds();
            j["protected_media_identity_epoch"] = session["identity_epoch"];
            j.remove("resume_media_after_close");
            j.remove("error");
            j.remove("finished");
            putJob(j);
            continue;
        }
        const auto pendingDirector = j["protected_pending_request"].toObject();
        const bool pendingModel = UnifiedAgent::hasPendingModel(j) || UnifiedAgent::hasPendingStart(j);
        const bool pendingMain = j["kind"] == "agent" && pendingDirector["role"] == "main" &&
            pendingDirector["run_id"] == j["id"] && !pendingDirector["request_id"].toString().isEmpty();
        const bool pendingVideo = ProductionOverview::hasVideoContinuationCheckpoint(j);
        const auto explicitStop = pendingModel || pendingMain || pendingVideo ? setting("explicit-stop/" + j["id"].toString()) : Object{};
        const bool explicitlyStopped = explicitStop["source"] == "user" && explicitStop["started"] == j["started"];
        if (pendingModel && !owner.toString().isEmpty() && j["protected_account_id"] == owner &&
            (j["status"] == "running" || (j["status"] == "unknown" && j["resume_after_close"] == true)) &&
            !explicitlyStopped) {
            j["status"]="queued";
            j["resume_after_close"]=true;
            j["queued_at"]=nowSeconds();
            j.remove("error");
            j.remove("finished");
            j.remove("live_director_tool");
            putJob(j);
            continue;
        }
        // A receipt lookup can be interrupted again after the scheduler consumes
        // resume_after_close. On the next launch verify the same pending request.
        const bool orderlyExit = j["status"] == "unknown" && j["stop_source"] == "client_exit";
        const bool interruptedWithoutReceiptLookup = j["status"] == "running" ||
            (j["status"] == "unknown" && j["error"] == "上次退出时任务尚未结束，请按原任务号核对");
        if ((pendingMain || pendingVideo) && !owner.toString().isEmpty() && j["protected_account_id"] == owner && !explicitlyStopped &&
            j["workspace_approval"].toObject()["state"] != "waiting" && !j["production_task"].toObject()["paused"].toBool() &&
            (orderlyExit || interruptedWithoutReceiptLookup)) {
            j["status"]="queued";
            j["resume_after_close"]=true;
            j["stop_source"]="client_exit";
            if (pendingMain) {
                j["receipt_lookup_from"]="unknown";
                j["continue_after_receipt_lookup"]=true;
            }
            j["queued_at"]=nowSeconds();
            j.remove("error");
            j.remove("finished");
            j.remove("live_director_tool");
            j.remove("live_director_wait");
            putJob(j);
            continue;
        }
        if (j["kind"] == "agent" && j["receipt_lookup_from"].isString()) {
            if (j["resume_after_close"]==true && j["status"]=="queued") continue;
            const auto previous = j.take("receipt_lookup_from");
            j["status"] = previous;
            j["receipt_check"] = Object{{"status", "unverified"}, {"message", "上次退出时原回执查询未完成，可从制作队列继续核对。"}};
            putJob(j);
            continue;
        }
        if (j["status"] == "running") {
            j.remove("live_thinking_summary");
            j.remove("live_director_tool");
            j.remove("live_director_wait");
            const bool unsubmitted = (j["kind"] == "storyboard-review" && j["storyboard_review_pending"].toObject().isEmpty() &&
                j["storyboard_review_request"].toObject().isEmpty()) || (j["kind"] == "generation" && !j["submitted"].toBool() &&
                !j["protected_media_attempted"].toBool() && j["external_id"].toString().isEmpty() &&
                j["provider_result"].toObject().isEmpty());
            const auto local = j["payload"].toObject()["local_media"].toObject();
            const bool resumeOriginal = j["kind"] == "generation" && j["submitted"].toBool() &&
                !owner.toString().isEmpty() && owner == local["owner"] && owner == j["protected_media_account_id"] &&
                (!j["external_id"].toString().isEmpty() || !j["provider_result"].toObject().isEmpty());
            j["status"] = unsubmitted || resumeOriginal || resumeProtected ? "queued" : "unknown";
            if (resumeProtected) j["protected_media_identity_epoch"] = session["identity_epoch"];
            j["error"] = unsubmitted || resumeOriginal || resumeProtected ? "" : "上次退出时任务尚未结束，请按原任务号核对";
            putJob(j);
        }
    }
}
Object Store::setting(const QString &name) const {
    auto q = query("SELECT body FROM settings WHERE name=?", {name});
    return q.next() ? protectedObject(q.value(0).toByteArray()) : Object{};
}
QMap<QString, Object> Store::settingsWithPrefix(const QString &prefix) const {
    QMap<QString, Object> settings;
    auto q = query("SELECT name,body FROM settings WHERE name>=? AND name<?",
                   {prefix, prefix + QChar(0xffff)});
    while (q.next()) {
        const auto body = protectedObject(q.value(1).toByteArray());
        if (!body.isEmpty()) settings.insert(q.value(0).toString(), body);
    }
    return settings;
}
void Store::setSetting(const QString &name, const Object &value) {
    query("INSERT INTO settings VALUES(?,?) ON CONFLICT(name) DO UPDATE SET body=excluded.body",
          {name, Access::protect(json(value))});
}
bool Store::compareSetSetting(const QString &name, const Object &expected, const Object &replacement, const std::function<bool()> &validate) {
    query("BEGIN IMMEDIATE");
    try {
        if (setting(name) != expected || (validate && !validate())) {
            require(db_.commit(), "配置比较读取提交失败");
            return false;
        }
        setSetting(name, replacement);
        require(db_.commit(), "配置比较更新提交失败");
        return true;
    } catch (...) {
        db_.rollback();
        throw;
    }
}
Object Store::canvas(const QString &project) const {
    auto q=query("SELECT body FROM canvases WHERE project=?",{project});
    return q.next()?QJsonDocument::fromJson(q.value(0).toByteArray()).object():Object{};
}
void Store::protectPrivateStorage(){
    bool changed=false;query("PRAGMA secure_delete=ON");query("BEGIN IMMEDIATE");
    try{
        for(const auto &table:QStringList{"settings","jobs"}){
            const auto key=table=="settings"?QString("name"):QString("id");auto rows=query("SELECT "+key+",body FROM "+table);QList<QPair<QString,QByteArray>> legacy;
            while(rows.next()){auto bytes=rows.value(1).toByteArray();if(!bytes.startsWith("FBWX-DPAPI-1\n"))legacy.append({rows.value(0).toString(),bytes});}
            rows.finish();for(const auto &entry:legacy){query("UPDATE "+table+" SET body=? WHERE "+key+"=?",{Access::protect(entry.second),entry.first});changed=true;}
        }
        require(db_.commit(),"私有配置迁移提交失败");
    }catch(...){db_.rollback();throw;}
    if(changed){query("PRAGMA wal_checkpoint(TRUNCATE)");query("VACUUM");}
}
Object Store::saveCanvas(const QString &project,int revision,Object document) {
    get(project);
    require(json(document).size()<=4*1024*1024,"画布文档超过 4 MB，请拆分为多个项目");
    document["revision"]=revision+1;
    auto q=revision==0?query("INSERT OR IGNORE INTO canvases VALUES(?,?,?)",{project,1,json(document)}):
        query("UPDATE canvases SET revision=?,body=? WHERE project=? AND revision=?",{revision+1,json(document),project,revision});
    require(q.numRowsAffected()==1,"画布已在另一处更新，本次修改未覆盖原文档，请重新打开画布核对");
    return document;
}
QString Store::exportPackage(const QString &project, const QString &file) const {
    auto p = get(project);
    auto items = media(project);
    qint64 total = 0;
    for (const auto &v : items)
        total += v.toObject()["bytes"].toInteger();
    require(total <= 512 * 1024 * 1024, "工程包媒体超过 512 MB");
    QByteArray archive;
    QBuffer output(&archive);
    require(output.open(QIODevice::WriteOnly), "无法建立工程包缓冲");
    QZipWriter zip(&output);
    auto canvasState=canvas(project);canvasState.remove("cloud_id");canvasState.remove("cloud_revision");canvasState.remove("cloud_fingerprint");canvasState.remove("uploaded");
    zip.addFile("manifest.json",json(Access::publicValue(Object{{"schema", "fbwx-project-package/1"}, {"project", p}, {"media", items},{"canvas",canvasState}}), true));
    QSet<QString> included;
    for (const auto &v : items) {
        auto m = v.toObject();
        auto name = validFile(string(m, "file"));
        if (!included.contains(name)) {
            zip.addFile("media/" + name, readBytes(mediaPath(string(m, "id"), project)));
            included.insert(name);
        }
    }
    zip.close();
    require(zip.status() == QZipWriter::NoError, "工程包写入失败");
    writeBytes(file, archive);
    return file;
}
Object Store::importPackage(const QString &file) {
    QZipReader zip(file);
    auto entries = zip.fileInfoList();
    qint64 total = 0;
    QSet<QString> names;
    require(entries.size() <= 1001, "项目包条目数量超限");
    for (const auto &entry : entries) {
        require(entry.isFile && !entry.isSymLink && !names.contains(entry.filePath) &&
                    entry.size <= 256 * 1024 * 1024,
                "项目包包含非法条目");
        names.insert(entry.filePath);
        total += entry.size;
    }
    require(total <= 512 * 1024 * 1024 && names.contains("manifest.json"), "项目包大小或清单不正确");
    auto manifestBytes = zip.fileData("manifest.json");
    require(manifestBytes.size() <= 2 * 1024 * 1024, "项目清单过大");
    auto manifest = QJsonDocument::fromJson(manifestBytes).object();
    require(manifest["schema"] == "fbwx-project-package/1", "不是支持的导演工程包");
    auto source = manifest["project"].toObject(),
         p = freshProject(string(source, "title"), string(source, "source"));
    for (const auto &key : fields)
        p[key] = source[key];
    QHash<QString, QString> mapping;
    Array prepared;
    QSet<QString> allowed{"manifest.json"};
    require(manifest["media"].isArray() && manifest["media"].toArray().size() <= 1000, "媒体清单不正确");
    for (const auto &v : manifest["media"].toArray()) {
        auto m = v.toObject();
        auto name = validFile(string(m, "file"));
        allowed.insert("media/" + name);
        auto bytes = zip.fileData("media/" + name);
        require(
            !bytes.isEmpty() &&
                QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex()) ==
                    string(m, "sha256"),
            "媒体摘要不匹配");
        require(!mapping.contains(string(m, "id")), "媒体编号重复");
        auto newId = uid("media");
        mapping.insert(string(m, "id"), newId);
        m["id"] = newId;
        m["project"] = p["id"];
        require(m["bytes"].toInteger() == bytes.size(), "媒体长度与清单不一致");
        if (!QFileInfo::exists(directory_ + "/media/" + name))
            writeBytes(directory_ + "/media/" + name, bytes);
        prepared.append(m);
    }
    require(names == allowed && zip.status() == QZipReader::NoError, "工程包包含清单以外的内容");
    auto remap = [&](Object o, const QString &key) {
        if (o.contains(key) && !o[key].toString().isEmpty()) {
            require(mapping.contains(o[key].toString()), "工程包引用缺失的媒体");
            o[key] = mapping.value(o[key].toString());
        }
        return o;
    };
    Array assets, shots, clips, reviews;
    for (const auto &v : p["assets"].toArray()) {
        auto a = v.toObject();
        Array versions;
        for (const auto &version : a["versions"].toArray())
            versions.append(remap(version.toObject(), "media_id"));
        a["versions"] = versions;
        assets.append(a);
    }
    for (const auto &v : p["shots"].toArray()) {
        auto s = remap(v.toObject(), "storyboard");
        if (!s["imageReview"].toString().isEmpty()) {
            s["importedImageReview"] = s.value("imageReview");
            s["imageReview"] = "";
        }
        s.remove("wan_prompt_basis");
        shots.append(s);
    }
    for (const auto &v : p["timeline"].toArray())
        clips.append(remap(v.toObject(), "media_id"));
    for (const auto &v : p["reviews"].toArray()) {
        auto r = remap(v.toObject(), "media_id");
        r["imported_status"] = r.value("status");
        r["status"] = "unverified";
        r.remove("contextHash");
        reviews.append(r);
    }
    p["assets"] = assets;
    p["shots"] = shots;
    p["timeline"] = clips;
    p["reviews"] = reviews;
    QSet<QString> importedMediaIds;
    for (const auto &value : mapping) importedMediaIds.insert(value);
    auto linkedId = [&](const QString &value) {
        if (value.isEmpty()) return value;
        if (mapping.contains(value)) return mapping.value(value);
        require(importedMediaIds.contains(value), "工程包引用缺失的媒体");
        return value;
    };
    const QStringList mediaFields{"media_id", "source_media_id", "document_media_id", "geometry_media_id", "storyboard"};
    std::function<QJsonValue(const QJsonValue &)> remapLinks = [&](const QJsonValue &value) -> QJsonValue {
        if (value.isArray()) {
            Array result;
            for (const auto &item : value.toArray()) result.append(remapLinks(item));
            return result;
        }
        if (!value.isObject()) return value;
        auto result = value.toObject();
        for (auto it = result.begin(); it != result.end(); ++it) {
            if (mediaFields.contains(it.key()) && it.value().isString())
                it.value() = linkedId(it.value().toString());
            else if (it.key() == "reference_media_ids" && it.value().isArray()) {
                Array references;
                for (const auto &id : it.value().toArray()) references.append(linkedId(id.toString()));
                it.value() = references;
            } else it.value() = remapLinks(it.value());
        }
        return result;
    };
    p = remapLinks(p).toObject();
    prepared = remapLinks(prepared).toArray();
    Array importedFacts;
    for (const auto &value : p["facts"].toArray()) {
        auto fact = value.toObject();
        if (fact["kind"] == "confirmed_decision" && fact.contains("source_job_id")) {
            fact["imported_source_job_id"] = fact.take("source_job_id");
            fact["decision_origin"] = "imported_project";
        }
        importedFacts.append(fact);
    }
    p["facts"] = importedFacts;
    p["shots"] = DirectionContract::normalizePatch(p, {{"shots", p["shots"]}})["shots"];
    query("BEGIN IMMEDIATE");
    try {
        for (const auto &v : prepared) {
            auto m = v.toObject();
            query("INSERT INTO media VALUES(?,?,?)", {string(m, "id"), string(p, "id"), json(m)});
        }
        validate(p);
        query("INSERT INTO projects VALUES(?,?,?,?)", {string(p, "id"), 1, json(p), nowSeconds()});
        query("INSERT INTO history VALUES(?,?,?,?,?)",
              {string(p, "id"), 1, json(p), "从便携工程包导入", nowSeconds()});
        auto canvasState=manifest["canvas"].toObject();if(!canvasState.isEmpty()){
            auto local=canvasState["local_media"].toObject();for(auto i=local.begin();i!=local.end();++i){require(mapping.contains(i.value().toString()),"画布素材引用缺失");i.value()=mapping.value(i.value().toString());}
            canvasState["local_media"]=local;canvasState["revision"]=1;canvasState.remove("cloud_id");canvasState.remove("cloud_revision");canvasState.remove("cloud_fingerprint");canvasState.remove("uploaded");
            query("INSERT INTO canvases VALUES(?,?,?)",{string(p,"id"),1,json(canvasState)});
        }
        require(db_.commit(), "导入提交失败");
    } catch (...) {
        db_.rollback();
        throw;
    }
    return p;
}

Rules::Rules(QString root) : root_(QFileInfo(root).absoluteFilePath()) {
#if FBWX_DEVELOPER_BUILD
    if(QFileInfo(root_).isFile())bundle_=QJsonDocument::fromJson(Access::unprotect(readBytes(root_))).object();
#endif
}
Rules::Rules(QString root, Object bundle)
    : root_(std::move(root)), bundle_(std::move(bundle)), localBundle_(true) {}

Rules Rules::openLocalBundle(const QString &path, const QString &accountId, const QString &sealedDigest) {
    const QFileInfo file(path);
    require(!accountId.isEmpty(), "请先验证导演台账号");
    require(file.isFile() && !file.isSymLink() && file.size() <= 8 * 1024 * 1024, "本机导演资料包不可用");
    const auto sealed = readBytes(file.absoluteFilePath());
    require(sealed.startsWith("FBWX-DPAPI-1\n"), "本机导演资料包未加密");
    require(sealedDigest.isEmpty() || QString::fromLatin1(QCryptographicHash::hash(sealed, QCryptographicHash::Sha256).toHex()) == sealedDigest,
            "本机导演资料包已变化，请重新导入原授权文件");
    const auto bundle = QJsonDocument::fromJson(Access::unprotect(sealed)).object();
    const auto documents = bundle["documents"].toObject();
    require(bundle["format"] == "fbwx-local-director/1" && bundle["owner"] == accountId &&
            !bundle["version"].toString().trimmed().isEmpty() && !documents["SKILL.md"].toString().trimmed().isEmpty(),
            "本机导演资料包版本或账号不匹配");
    return Rules(file.absoluteFilePath(), bundle);
}

QString Rules::version() const {
    if(!bundle_.isEmpty())return bundle_["version"].toString();
    QFile file(root_ + "/VERSION");
    if (file.open(QIODevice::ReadOnly))
        return QString::fromUtf8(file.readAll()).trimmed();
    return "unknown";
}
Object Rules::read(const QString &stage, int offset, const QString &document, const QString &model) const {
    require(localBundle_ || Access::developmentBuild(), "本机导演资料包尚未通过授权核验");
    const QMap<QString, QStringList> routes{
        {"P0", {"ONBOARDING SKILL.md"}},
        {"P0A", {"story_bible.md", "emotion_curve.md"}},
        {"P1", {"creative_baseline.md", "scene-direction-and-execution.md"}},
        {"P2", {"character_assets.md", "ASSET-SYSTEM SKILL.md"}},
        {"P3", {"ASSET-SYSTEM SKILL.md"}},
        {"P4", {"storyboard.md", "scene-direction-and-execution.md"}},
        {"P5", {"video_prompts.md", "codex-director-handoff.md"}},
        {"P6", {"batch-premium-production.md", "codex-director-handoff.md"}}};
    require(routes.contains(stage) && offset >= 0, "阶段须为 P0/P0A/P1/P2/P3/P4/P5/P6，offset 须为非负整数");
    QStringList available;
    if(!bundle_.isEmpty())available=bundle_["documents"].toObject().keys();
    else {QDirIterator iterator(root_, {"*.md"}, QDir::Files, QDirIterator::Subdirectories);
    while (iterator.hasNext())available.append(QDir(root_).relativeFilePath(iterator.next()));}
    require(available.contains("SKILL.md"), "导演技能尚未安装");
    if (!available.contains("references/wan3-official.md") && !bundle_["wan"].toString().isEmpty())
        available.append("references/wan3-official.md");
    available.sort();
    QStringList selected;
    if (QStringList{"P0", "P0A", "P1"}.contains(stage) && available.contains("references/model-selection.md"))
        selected.append("references/model-selection.md");
    const auto selectedFamily = ModelSelection::family(model);
    QString modelDocument;
    if (selectedFamily == "wan3")
        modelDocument = "references/wan3-execution.md";
    else if (selectedFamily == "sd2.5")
        modelDocument = "references/seedance25-auto-production.md";
    else if (selectedFamily == "h3")
        modelDocument = "references/h3-execution.md";
    if (QStringList{"P1", "P2", "P3", "P4", "P5", "P6"}.contains(stage) &&
        !modelDocument.isEmpty() && available.contains(modelDocument))
        selected.append(modelDocument);
    if (selected.contains("references/wan3-execution.md") && available.contains("references/wan3-official.md"))
        selected.append("references/wan3-official.md");
    if (QStringList{"P1", "P4", "P6"}.contains(stage) && available.contains("references/audiovisual-editing.md"))
        selected.append("references/audiovisual-editing.md");
    if (stage == "P6" && available.contains("references/media-adoption.md"))
        selected.append("references/media-adoption.md");
    for (const auto &name : routes.value(stage))
        selected.append("references/" + name);
    selected.append({"SKILL.md", "references/local-integration-policy.md"});
    selected.removeDuplicates();
    if (!document.isEmpty()) {
        require(available.contains(document), "规则文档不在技能目录中");
        selected = {document};
    }
    QString content;
    Array documents;
    for (const auto &path : selected) {
        auto bytes = bundle_.isEmpty() ? readBytes(root_ + "/" + path) : bundle_["documents"].toObject()[path].toString().toUtf8();
        require(!localBundle_ || !bytes.isEmpty() || (path == "references/wan3-official.md" && !bundle_["wan"].toString().isEmpty()),
                "本机导演资料包缺少当前阶段必须资料");
        if (path == "references/wan3-official.md" && bytes.isEmpty()) bytes = bundle_["wan"].toString().toUtf8();
        const auto start = content.size();
        content += "\n--- " + path + " ---\n" + QString::fromUtf8(bytes);
        documents.append(Object{
            {"name", path},
            {"start_offset", start}, {"end_offset", content.size()},
            {"sha256",
             QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex())}});
    }
    require(offset <= content.size(), "读取位置超出当前规则内容，请使用返回的 next_offset");
    const auto chunk = content.mid(offset, 24000);
    Array covered;
    for (const auto &value : documents) {
        auto item = value.toObject();
        if (item["start_offset"].toInteger() >= offset + chunk.size() || item["end_offset"].toInteger() <= offset)
            continue;
        item["complete_in_page"] = item["start_offset"].toInteger() >= offset &&
                                   item["end_offset"].toInteger() <= offset + chunk.size();
        covered.append(item);
    }
    return {{"available", true},
            {"version", version()},
            {"stage", stage},
            {"model", model},
            {"content", chunk},
            {"offset", offset},
            {"total_characters", content.size()},
            {"covered_documents", covered},
            {"next_offset", offset + chunk.size() < content.size() ? QJsonValue(offset + chunk.size())
                                                                   : QJsonValue(QJsonValue::Null)},
            {"documents", documents},
            {"available_documents", QJsonArray::fromStringList(available)}};
}
QString Rules::wanSkill() const {
    require(localBundle_ || Access::developmentBuild(), "本机导演资料包尚未通过授权核验");
    if (!bundle_.isEmpty() && bundle_["documents"].toObject().contains("references/wan3-official.md"))
        return bundle_["documents"].toObject()["references/wan3-official.md"].toString();
    if(!bundle_.isEmpty())return bundle_["wan"].toString();
    if (QFileInfo::exists(root_ + "/references/wan3-official.md"))
        return QString::fromUtf8(readBytes(root_ + "/references/wan3-official.md"));
    return QString::fromUtf8(readBytes(QCoreApplication::applicationDirPath() + "/rules/wan3-pe/SKILL.md"));
}

