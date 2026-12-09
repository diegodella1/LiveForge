#pragma once
#include <QObject>
#include <QStringList>
#include <QVariantList>

class AboutInfo : public QObject {
    Q_OBJECT
public:
    using QObject::QObject;
    Q_INVOKABLE QString versions() const;
    Q_INVOKABLE QVariantList components() const;
    Q_INVOKABLE QStringList noticeNames();
    Q_INVOKABLE QString noticeText(int index);
private:
    QStringList noticePaths_;
};
