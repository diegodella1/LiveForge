#pragma once

#include <QKeySequence>
#include <QObject>
#include <QVariantList>
#include <array>

class KeyboardBindings : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList actions READ actions NOTIFY changed)
public:
    KeyboardBindings();
    QVariantList actions() const;
    Q_INVOKABLE QString assign(int index, int key, int modifiers);
    Q_INVOKABLE QString clear(int index);
    Q_INVOKABLE QString restoreDefaults();

signals:
    void changed();

private:
    using Profile = std::array<QKeySequence, 5>;
    QString validate(const Profile &profile) const;
    QString apply(const Profile &profile);
    static Profile defaults();
    Profile profile_;
};
