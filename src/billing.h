#pragma once
#include "store.h"

namespace Billing {
Object summarize(const Object &project, const Array &jobs);
QString amount(const QJsonValue &value, const QString &unit);
}

Array billingTests();
