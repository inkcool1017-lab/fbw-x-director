#pragma once
#include "store.h"

namespace SupportReport {
void recordNetwork(Array &events, const QString &path, const QString &event, int status);
Object snapshot(const Object &project, const Array &jobs, const Array &network, const QString &view,
                bool includeChat, const QString &id);
}
