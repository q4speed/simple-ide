// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <QtCore>
#include <memory>
namespace terminals {
class Session final : public QObject {
    Q_OBJECT
    struct Impl;
    std::unique_ptr<Impl> impl;

  public:
    explicit Session(QObject *parent = nullptr);
    ~Session() override;
    void start(QString program, QStringList arguments, QString cwd, QProcessEnvironment environment, int rows,
               int columns);
    bool write(const QByteArray &);
    void resize(int rows, int columns);
    void stop();
    QProcess *process() const;
    bool running() const;
  signals:
    void output(QByteArray);
    void error(QString);
    void ended(int);
};
} // namespace terminals
