#pragma once

#include <QKeySequence>
#include <QObject>
#include <QUrl>
#include <QVariantList>
#include <array>

class Studio;

class KeyboardBindings : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList actions READ actions NOTIFY changed)
public:
    explicit KeyboardBindings(Studio &studio);
    QVariantList actions() const;
    Q_INVOKABLE QString assign(int index, int key, int modifiers);
    Q_INVOKABLE QString clear(int index);
    Q_INVOKABLE QString restoreDefaults();
    Q_INVOKABLE QString writeStudioProfile(const QUrl &file) const;
    Q_INVOKABLE QString readStudioProfile(const QUrl &file);

signals:
    void changed();

private:
    using Profile = std::array<QKeySequence, 5>;
    QString validate(const Profile &profile) const;
    QString apply(const Profile &profile);
    static Profile defaults();
    Studio &studio_;
    Profile profile_;
};
