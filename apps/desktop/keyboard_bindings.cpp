#include "keyboard_bindings.h"

#include <QSettings>

namespace {
constexpr auto settingsKey = "keyboard/liveActions";
constexpr std::array<const char *, 5> ids{"cut", "fade", "blackout", "nextClip", "holdSchedule"};
constexpr std::array<const char *, 5> labels{
    QT_TRANSLATE_NOOP("KeyboardBindings", "Cut"),
    QT_TRANSLATE_NOOP("KeyboardBindings", "Fade"),
    QT_TRANSLATE_NOOP("KeyboardBindings", "Fade to black / Restore Program"),
    QT_TRANSLATE_NOOP("KeyboardBindings", "Next playlist clip"),
    QT_TRANSLATE_NOOP("KeyboardBindings", "Hold / Resume scheduled starts"),
};
constexpr std::array reserved{
    QKeySequence::Open, QKeySequence::Save, QKeySequence::SaveAs, QKeySequence::Quit, QKeySequence::Close,
    QKeySequence::Cut, QKeySequence::Copy, QKeySequence::Paste, QKeySequence::SelectAll,
    QKeySequence::Undo, QKeySequence::Redo, QKeySequence::Cancel,
};
}

KeyboardBindings::Profile KeyboardBindings::defaults()
{
    return {QKeySequence(Qt::ControlModifier | Qt::Key_Return),
            QKeySequence((Qt::ControlModifier | Qt::ShiftModifier) | Qt::Key_Return), {}, {}, {}};
}

KeyboardBindings::KeyboardBindings() : profile_(defaults())
{
    const auto saved = QSettings(QSettings::defaultFormat(), QSettings::UserScope, QStringLiteral("LiveForge"), QStringLiteral("LiveForge")).value(settingsKey).toMap();
    auto restored = profile_;
    for (size_t index = 0; index < restored.size(); ++index) {
        const auto value = saved.constFind(QLatin1String(ids[index]));
        if (value != saved.cend())
            restored[index] = QKeySequence::fromString(value->toString());
    }
    if (validate(restored).isEmpty())
        profile_ = restored;
}

QVariantList KeyboardBindings::actions() const
{
    QVariantList result;
    for (size_t index = 0; index < profile_.size(); ++index) {
        result.append(QVariantMap{{"id", QLatin1String(ids[index])}, {"name", tr(labels[index])},
                                 {"sequence", profile_[index].toString()},
                                 {"display", profile_[index].toString(QKeySequence::NativeText)}});
    }
    return result;
}

QString KeyboardBindings::validate(const Profile &profile) const
{
    for (size_t index = 0; index < profile.size(); ++index) {
        const auto &shortcut = profile[index];
        if (shortcut.isEmpty())
            continue;
        const auto combination = shortcut[0];
        const auto key = combination.key();
        const bool functionKey = key >= Qt::Key_F1 && key <= Qt::Key_F35;
        const bool modifier = combination.keyboardModifiers()
            & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier);
        if (shortcut.count() != 1 || key == Qt::Key_unknown || key == Qt::Key_Escape
            || (key >= Qt::Key_Shift && key <= Qt::Key_Alt) || (!functionKey && !modifier))
            return tr("Use a function key or a combination with Ctrl, Alt or Meta.");
        for (auto command : reserved) {
            if (QKeySequence::keyBindings(command).contains(shortcut))
                return tr("This key combination is reserved.");
        }
        for (size_t other = index + 1; other < profile.size(); ++other) {
            if (shortcut == profile[other])
                return tr("%1 and %2 use the same key combination.").arg(tr(labels[index]), tr(labels[other]));
        }
    }
    return {};
}

QString KeyboardBindings::apply(const Profile &profile)
{
    const auto error = validate(profile);
    if (!error.isEmpty() || profile == profile_)
        return error;
    QVariantMap saved;
    for (size_t index = 0; index < profile.size(); ++index)
        saved.insert(QLatin1String(ids[index]), profile[index].toString());
    QSettings settings(QSettings::defaultFormat(), QSettings::UserScope, QStringLiteral("LiveForge"), QStringLiteral("LiveForge"));
    settings.setValue(settingsKey, saved);
    settings.sync();
    if (settings.status() != QSettings::NoError)
        return tr("Keyboard shortcuts could not be saved.");
    profile_ = profile;
    emit changed();
    return {};
}

QString KeyboardBindings::assign(int index, int key, int modifiers)
{
    if (index < 0 || size_t(index) >= profile_.size())
        return tr("Choose an action first.");
    auto updated = profile_;
    updated[size_t(index)] = QKeySequence(QKeyCombination(Qt::KeyboardModifiers(modifiers), Qt::Key(key)));
    return apply(updated);
}

QString KeyboardBindings::clear(int index)
{
    if (index < 0 || size_t(index) >= profile_.size())
        return tr("Choose an action first.");
    auto updated = profile_;
    updated[size_t(index)] = QKeySequence();
    return apply(updated);
}

QString KeyboardBindings::restoreDefaults()
{
    return apply(defaults());
}
