#pragma once

#include "engine.h"

namespace LocalDirectorMedia {
using Wire = std::function<QByteArray(const QUrl &, const QByteArray &, bool authenticated)>;
Array catalog(Store &store);
void validateProfiles(const Array &vendorProfiles);
void configure(Store &store, const Array &vendorProfiles);
bool isLocal(const Object &job);
Object binding(Store &store, const QString &route);
Array run(Store &store, Object &job, const Cancel &cancel, const Progress &progress, const Wire &wire = {});
}
