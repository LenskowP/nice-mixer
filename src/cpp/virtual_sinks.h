#pragma once

#include <QString>
#include <memory>

class VirtualSinks {
public:
    VirtualSinks();
    ~VirtualSinks();
    bool create(const QString &name, QString &error);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
