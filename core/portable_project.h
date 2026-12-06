#pragma once

#include <QByteArray>
#include <QPair>
#include <QUrl>

namespace PortableProject {
QPair<QUrl, QByteArray> validate(const QUrl &directory, qint64 metadataLimit);
}
