#pragma once
#include "store.h"

namespace Documents {
bool supported(const QString &file);
Object read(const QString &file);
Object excerpt(Store &store, const QString &project, const QString &media,
               int offset = 0, int length = 12000);
}
