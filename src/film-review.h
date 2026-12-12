#pragma once
#include "store.h"

namespace FilmReview {
QString protocol();
Array states(const Object &project, const Array &media);
Object metadata(const Object &input);
Object validate(const Object &input, const Object &result);
}
Array filmReviewTests(const QString &appRoot, const QString &skillRoot);
