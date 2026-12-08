#pragma once

#include <QMap>
#include <QString>
#include <memory>

class NdiTally final {
public:
    struct State {
        bool program = false;
        bool preview = false;
        bool operator==(const State &) const = default;
    };
    struct Source {
        QString name;
        QString address;
        bool operator==(const Source &) const = default;
        bool operator<(const Source &other) const
        {
            return name == other.name ? address < other.address : name < other.name;
        }
    };
    using Sources = QMap<Source, State>;

    NdiTally();
    ~NdiTally();
    void update(Sources sources);

private:
    struct Worker;
    std::unique_ptr<Worker> worker_;
};
