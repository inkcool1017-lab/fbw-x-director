#pragma once
#include "engine.h"

namespace ProtectedDirector {
using Headers = QMap<QByteArray, QByteArray>;
using ThinkingUpdate = std::function<void(const QString &)>;
struct Response {
    int status = 0;
    QByteArray body;
    QByteArray contentRange;
    QByteArray contentType;
    Headers headers;
};
Response request(Store &store, const QByteArray &method, const QString &path,
                 const QByteArray &body, const Cancel &cancel, const Headers &headers = {}, int timeoutMs = 180000,
                 const ThinkingUpdate &thinkingUpdate = {});
}
Array protectedHttpTests();
