// SPDX-License-Identifier: GPL-3.0-only
#include "navigation/codenavigation.h"
#include "editor/editor.h"
#include "languageregistry.h"
#include "processsupervisor.h"
#include "project/projectwindow_p.h"
#include <QtTest>
#include <iostream>
#include <stdexcept>
#include <thread>
namespace {
void check(bool ok, const char *why) {
    if (!ok)
        throw std::runtime_error(why);
}
bool await(std::function<bool()> fn, int limit = 12000) {
    QElapsedTimer time;
    time.start();
    while (!fn() && time.elapsed() < limit)
        QTest::qWait(10);
    return fn();
}
void put(QString path, QByteArray data) {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile file(path);
    check(file.open(QIODevice::WriteOnly), "fixture write");
    file.write(data);
}
void frame(QJsonObject object) {
    auto bytes = QJsonDocument(object).toJson(QJsonDocument::Compact);
    auto packet = "Content-Length: " + QByteArray::number(bytes.size()) + "\r\n\r\n" + bytes;
    std::cout.write(packet.constData(), 7);
    std::cout.flush();
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
    std::cout.write(packet.constData() + 7, packet.size() - 7);
    std::cout.flush();
}
int mock(QString target, bool malformed, bool multi) {
    QHash<QString, QString> documents;
    bool valid = true;
    while (std::cin.good()) {
        std::string line;
        int length = -1;
        while (std::getline(std::cin, line)) {
            if (line == "\r" || line.empty())
                break;
            if (line.rfind("Content-Length:", 0) == 0)
                length = std::stoi(line.substr(15));
        }
        if (length < 0 || length > 8 * 1024 * 1024)
            return 2;
        QByteArray body(length, '\0');
        std::cin.read(body.data(), length);
        auto object = QJsonDocument::fromJson(body).object();
        auto method = object["method"].toString();
        auto params = object["params"].toObject();
        auto doc = params["textDocument"].toObject();
        if (method == "initialize")
            frame({{"jsonrpc", "2.0"},
                   {"id", object["id"]},
                   {"result", QJsonObject{{"capabilities", QJsonObject{{"textDocumentSync", 2},
                                                                       {"definitionProvider", true},
                                                                       {"typeDefinitionProvider", true},
                                                                       {"positionEncoding", "utf-16"}}}}}});
        else if (method == "textDocument/didOpen")
            documents[doc["uri"].toString()] = doc["text"].toString();
        else if (method == "textDocument/didChange") {
            auto change = params["contentChanges"].toArray().first().toObject();
            auto previous = documents.value(doc["uri"].toString());
            auto end = change["range"].toObject()["end"].toObject();
            valid &= end["line"].toInt() == previous.count('\n') &&
                     end["character"].toInt() == previous.size() - previous.lastIndexOf('\n') - 1;
            documents[doc["uri"].toString()] = change["text"].toString();
            frame({{"jsonrpc", "2.0"},
                   {"method", "textDocument/publishDiagnostics"},
                   {"params", QJsonObject{{"uri", doc["uri"]},
                                          {"version", doc["version"]},
                                          {"diagnostics", QJsonArray{}}}}});
        } else if (method == "textDocument/didClose")
            documents.remove(doc["uri"].toString());
        else if (method == "textDocument/definition" || method == "textDocument/typeDefinition") {
            QFile requests(target + ".requests");
            if (requests.open(QIODevice::Append))
                requests.write("query\n");
            if (malformed) {
                std::cout << "Content-Length: nope\r\n\r\n" << std::flush;
                continue;
            }
            if (!valid || !documents.contains(doc["uri"].toString())) {
                frame({{"jsonrpc", "2.0"},
                       {"id", object["id"]},
                       {"error", QJsonObject{{"code", -1}, {"message", "document sync invalid"}}}});
                continue;
            }
            QJsonObject range{{"start", QJsonObject{{"line", 2}, {"character", 4}}},
                              {"end", QJsonObject{{"line", 2}, {"character", 8}}}};
            QJsonArray values{QJsonObject{{"targetUri", navigation::uri(target)},
                                          {"targetRange", range},
                                          {"targetSelectionRange", range}}};
            if (multi)
                values << QJsonObject{{"uri", navigation::uri(target + ".second.hpp")}, {"range", range}};
            frame({{"jsonrpc", "2.0"}, {"id", object["id"]}, {"result", values}});
        } else if (method == "workspace/executeCommand") {
            if (params["command"].toString() == "fixture.error")
                frame({{"jsonrpc", "2.0"},
                       {"id", object["id"]},
                       {"error", QJsonObject{{"code", -1}, {"message", "fixture setup failed"}}}});
            else
                frame({{"jsonrpc", "2.0"}, {"id", object["id"]}, {"result", true}});
        } else if (method == "shutdown")
            frame({{"jsonrpc", "2.0"}, {"id", object["id"]}, {"result", QJsonValue(QJsonValue::Null)}});
        else if (method == "exit")
            return 0;
    }
    return 0;
}
void realServer(navigation::Server server, QString root, QString file, QString source, QString target,
                int targetLine) {
    navigation::Client client(server, root);
    client.update(file, source);
    navigation::Reply reply;
    bool done = false;
    auto line = source.split('\n')[1];
    int column = line.indexOf("target");
    QElapsedTimer latency;
    latency.start();
    client.query(file, 1, column, false, [&](auto value) {
        reply = value;
        done = true;
    });
    check(await([&] { return done; }, 20000), "real server definition completes");
    if (!reply.error.isEmpty())
        qWarning() << reply.error;
    check(reply.error.isEmpty() && !reply.locations.isEmpty(), "real server returns definition");
    check(QFileInfo(reply.locations.first().path).canonicalFilePath() ==
                  QFileInfo(target).canonicalFilePath() &&
              reply.locations.first().line == targetLine,
          "cross-file definition target");
    qInfo() << server.id << "cold definition ms" << latency.elapsed();
    done = false;
    latency.restart();
    client.query(file, 1, column, false, [&](auto value) {
        reply = value;
        done = true;
    });
    check(await([&] { return done; }) && reply.error.isEmpty() && !reply.locations.isEmpty(),
          "warm definition resolves");
    qInfo() << server.id << "warm definition ms" << latency.elapsed();
    const bool python = server.language == "python";
    QString typed = python ? QString("from helper import Thing\nobj = Thing()\nobj\n")
                           : QString("#include \"helper.hpp\"\nint main(){Thing item;return 0;}\n");
    client.update(file, typed);
    done = false;
    client.query(file, python ? 2 : 1, python ? 0 : typed.split('\n')[1].indexOf("item"), true,
                 [&](auto value) {
                     reply = value;
                     done = true;
                 });
    check(await([&] { return done; }) && reply.error.isEmpty() && !reply.locations.isEmpty() &&
              QFileInfo(reply.locations.first().path).canonicalFilePath() ==
                  QFileInfo(target).canonicalFilePath() &&
              reply.locations.first().line == (python ? 3 : 0),
          "real type definition resolves unsaved variable across files");
    QFile changedDependency(target);
    check(changedDependency.open(QIODevice::ReadOnly), "read dependency");
    auto dependencyBytes = changedDependency.readAll();
    changedDependency.close();
    put(target, "\n\n" + dependencyBytes);
    client.filesChanged({{target, 2}});
    done = false;
    client.query(file, python ? 2 : 1, python ? 0 : typed.split('\n')[1].indexOf("item"), true,
                 [&](auto value) {
                     reply = value;
                     done = true;
                 });
    check(await([&] { return done; }) && reply.error.isEmpty() && !reply.locations.isEmpty() &&
              reply.locations.first().line == (python ? 5 : 2),
          "external dependency edits refresh server target positions");
    QString updated = server.language == "python" ? QString("unsaved = 42\nprint(unsaved)\n")
                                                  : QString("int main(){return 0;}\n");
    client.update(file, updated);
    if (server.language == "python") {
        done = false;
        client.query(file, 1, 7, false, [&](auto value) {
            reply = value;
            done = true;
        });
        check(await([&] { return done; }) && reply.error.isEmpty() && !reply.locations.isEmpty() &&
                  reply.locations.first().path == file && reply.locations.first().line == 0,
              "unsaved Python definition uses current buffer");
    }
    client.closeDocument(file);
    client.stop();
    check(await([&] { return !client.running(); }), "real server reaped");
}
} // namespace
int main(int argc, char **argv) {
    QApplication app(argc, argv);
    if (argc > 2 && QString(argv[1]).startsWith("--mock"))
        return mock(QString::fromLocal8Bit(argv[2]), QString(argv[1]) == "--mock-bad",
                    QString(argv[1]) == "--mock-multi");
    QCoreApplication::setOrganizationName("SimpleIDE.NavigationTest");
    QTemporaryDir settings, workspace;
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
    workbench::applyStyle(app);
    appearance::applyUiFont();
    auto root = QFileInfo(workspace.path()).canonicalFilePath();
    auto file = root + "/main.cpp", target = root + QString::fromUtf8("/中文 header.hpp");
    put(target, "\n\nint target(int);\n");
    put(file, "#include \"中文 header.hpp\"\nint main(){return target(1);}\n");
    try {
        languages::reload();
        QTemporaryDir languagePackage;
        QJsonObject languageManifest{
            {"apiVersion", 1},
            {"id", "test.navigation"},
            {"name", "Navigation fixture"},
            {"extensions", QJsonArray{".nav"}},
            {"syntax", QJsonObject{{"kind", "lexilla"}, {"lexer", "cpp"}}},
            {"languageServer", QJsonObject{{"languageId", "fixture"},
                                           {"program", app.applicationFilePath()},
                                           {"arguments", QJsonArray{"--mock", target}}}}};
        put(languagePackage.filePath("language.json"), QJsonDocument(languageManifest).toJson());
        languages::Registry declared;
        check(declared.reload({languagePackage.path()}).isEmpty() &&
                  declared.match("example.nav").languageServer["languageId"].toString() == "fixture",
              "language package can declare optional service");
        check(languages::registry().reload({languagePackage.path()}).isEmpty(), "register language service");
        const auto profiles = navigation::serverSettings(root);
        const auto runtime = navigation::profile("example.nav");
        check(profiles.last().profile.id == "test.navigation" &&
                  profiles.last().profile.arguments == runtime.arguments &&
                  profiles.last().profile.program == runtime.program &&
                  profiles.last().profile.language == runtime.language,
              "settings and runtime share language package service metadata");
        QSet<QString> keys;
        for (const auto &server : profiles)
            for (const auto &field : server.fields)
                keys.insert(field.key);
        check(keys.contains(navigation::interpreterKey(root)) &&
                  keys.contains("navigation/servers/javascript/typescriptSdk") &&
                  keys.contains("navigation/servers/javascript/vuePlugin"), "preserve language option keys");
        languages::reload();
        auto invalidManifest = languageManifest;
        auto invalidServer = invalidManifest["languageServer"].toObject();
        invalidServer["arguments"] = QJsonArray{42};
        invalidManifest["languageServer"] = invalidServer;
        put(languagePackage.filePath("language.json"), QJsonDocument(invalidManifest).toJson());
        check(!declared.reload({languagePackage.path()}, true).isEmpty() &&
                  declared.match("example.nav").id == "test.navigation",
              "invalid service preserves prior language registration");
        auto link = navigation::localLink(file, QString::fromUtf8("#include \"中文 header.hpp\""), 12, root);
        check(link.targets.size() == 1 && link.targets.first().path == target, "local Unicode include link");
        auto markdown =
            navigation::localLink(root + "/README.md", "[file](%E4%B8%AD%E6%96%87%20header.hpp)", 10, root);
        check(markdown.targets.size() == 1, "encoded markdown link");
        check(navigation::localLink(root + "/README.md", "[site](https://example.com)", 12, root)
                  .targets.isEmpty(),
              "remote link is not opened as a file");
        navigation::Server server{"mock", "cpp", app.applicationFilePath(), {"--mock", target}, {}, {}};
        server.setupCommand = {{"command", "fixture.setup"}};
        navigation::Client client(server, root);
        QString original = "// 中文😀\nint value;\n";
        client.update(file, original);
        bool done = false;
        navigation::Reply reply;
        client.query(file, 1, 4, false, [&](auto value) {
            reply = value;
            done = true;
        });
        check(await([&] { return done; }) && reply.error.isEmpty() && reply.locations.size() == 1 &&
                  reply.locations.first().column == 4,
              "fragmented frames and LocationLink accepted");
        client.update(file, "// 修改😀\nint changed;\n\n");
        bool canceled = false;
        client.query(file, 1, 2, false, [&](auto) { canceled = true; });
        done = false;
        client.query(file, 1, 4, true, [&](auto value) {
            reply = value;
            done = true;
        });
        check(await([&] { return done; }) && !canceled && reply.error.isEmpty(),
              "canceled result ignored and UTF16 full-range change accepted");
        client.update(file, "// new language\nvalue\n", "other-language");
        done = false;
        client.query(file, 1, 0, false, [&](auto value) {
            reply = value;
            done = true;
        });
        check(await([&] { return done; }) && reply.error.isEmpty(),
              "language change closes and reopens document before query");
        client.closeDocument(file);
        client.stop();
        check(await([&] { return !client.running(); }), "mock stopped");
        auto invalidSetup = server;
        invalidSetup.setupCommand = {{"command", "fixture.error"}};
        navigation::Client setupFailure(invalidSetup, root);
        setupFailure.update(file, "x");
        done = false;
        setupFailure.query(file, 0, 0, false, [&](auto value) {
            reply = value;
            done = true;
        });
        check(await([&] { return done; }) && reply.error.contains("fixture setup failed"),
              "failed initialization command reports error instead of querying unconfigured service");
        check(await([&] { return !setupFailure.running(); }), "failed setup process reaped");
        server.arguments = {"--mock-bad", target};
        navigation::Client malformed(server, root);
        malformed.update(file, "x");
        done = false;
        malformed.query(file, 0, 0, false, [&](auto value) {
            reply = value;
            done = true;
        });
        check(await([&] { return done; }) && !reply.error.isEmpty(), "invalid frames fail without hanging");
        malformed.cancel();
        malformed.stop();
        QWidget owner;
        CodeNavigation navigation(&owner);
        navigation.setProject(root);
        Editor sourceEditor, destination;
        sourceEditor.resize(800, 400);
        sourceEditor.show();
        QString include = QString::fromUtf8("#include \"中文 header.hpp\"\n");
        sourceEditor.load(file, include, false);
        navigation.attach(&sourceEditor, file);
        navigation::Location opened;
        int opens = 0;
        navigation.openTarget = [&](auto value) {
            opened = value;
            ++opens;
        };
        sourceEditor.code->setCursorPosition(0, 12);
        navigation.go(&sourceEditor);
        check(opens == 1 && opened.path == target, "keyboard navigation uses local link");
        navigation.back();
        check(opens == 2 && opened.path == file, "back navigation restores origin");
        navigation.forward();
        check(opens == 3 && opened.path == target, "forward navigation restores target");
        int byte = include.left(11).toUtf8().size();
        int x = sourceEditor.code->SendScintilla(QsciScintilla::SCI_POINTXFROMPOSITION, 0, byte),
            y = sourceEditor.code->SendScintilla(QsciScintilla::SCI_POINTYFROMPOSITION, 0, byte) + 6;
        auto move = [&](Qt::KeyboardModifiers modifiers, QPoint point) {
            QMouseEvent event(QEvent::MouseMove, QPointF(point),
                              QPointF(sourceEditor.code->viewport()->mapToGlobal(point)), Qt::NoButton,
                              Qt::NoButton, modifiers);
            QApplication::sendEvent(sourceEditor.code->viewport(), &event);
        };
        auto highlighted = [&](int indicator) {
            return sourceEditor.code->SendScintilla(QsciScintilla::SCI_INDICATORVALUEAT, indicator, byte) !=
                   0;
        };
        move(Qt::NoModifier, QPoint(x, y));
        QTest::qWait(100);
        check(!highlighted(21) && !highlighted(22), "ordinary hover retains syntax colors");
        move(Qt::ControlModifier, QPoint(x, y));
        check(highlighted(21) && highlighted(22),
              "modifier hover immediately underlines and colors text without resolving a target");
        QTest::qWait(1);
        check(sourceEditor.code->viewport()->cursor().shape() == Qt::PointingHandCursor && opens == 3,
              "hover uses hand cursor and never navigates");
        sourceEditor.grab().save("/tmp/navigation-hover-native.png");
        move(Qt::ControlModifier, QPoint(x + 1, y));
        QTest::qWait(10);
        check(highlighted(21) && highlighted(22) &&
                  sourceEditor.code->viewport()->cursor().shape() == Qt::PointingHandCursor,
              "moving inside marked token preserves hover feedback");
        QKeyEvent release(QEvent::KeyRelease, Qt::Key_Control, Qt::NoModifier);
        QApplication::sendEvent(&sourceEditor, &release);
        check(!highlighted(21) && !highlighted(22), "modifier release clears feedback across panes");
        QCursor::setPos(sourceEditor.code->viewport()->mapToGlobal(QPoint(x, y)));
        QTest::qWait(100);
        QKeyEvent press(QEvent::KeyPress, Qt::Key_Control, Qt::ControlModifier);
        QApplication::sendEvent(&sourceEditor, &press);
        check(await([&] { return highlighted(21) && highlighted(22); }),
              "pressing modifier after positioning mouse also marks link");
        move(Qt::ControlModifier, QPoint(x, y + 80));
        check(!highlighted(21) && !highlighted(22), "leaving link restores original syntax colors");
        QTest::mouseClick(sourceEditor.code->viewport(), Qt::LeftButton, Qt::ControlModifier, QPoint(x, y));
        check(opens == 4, "Cmd/Ctrl click activates link");

        QSettings().setValue("navigation/servers/cpp/program", app.applicationFilePath());
        QSettings().setValue("navigation/servers/cpp/arguments", QStringList{"--mock-multi", target});
        put(target + ".second.hpp", "// second target\n");
        qApp->setProperty("navigationSettingsRevision", 1);
        sourceEditor.load(file, "int x = symbol();\n", false);
        sourceEditor.code->setCursorPosition(0, 10);
        int previousOpens = opens;
        navigation.go(&sourceEditor);
        sourceEditor.code->append(" ");
        QTest::qWait(250);
        check(opens == previousOpens, "editing cancels stale navigation result");
        QTimer selection;
        QObject::connect(&selection, &QTimer::timeout, &app, [&] {
            if (auto menu = qobject_cast<QMenu *>(QApplication::activePopupWidget())) {
                if (menu->objectName() == "navigationTargets") {
                    selection.stop();
                    menu->setActiveAction(menu->actions().last());
                    QTest::keyClick(menu, Qt::Key_Return);
                }
            }
        });
        selection.start(10);
        navigation.go(&sourceEditor);
        check(await([&] { return opens > previousOpens; }) && opened.path == target + ".second.hpp",
              "multiple targets can be selected");
        navigation.stop();
        QSettings().setValue("navigation/servers/cpp/arguments", QStringList{"--mock", target});
        qApp->setProperty("navigationSettingsRevision", 2);
        QFile::remove(target + ".requests");
        auto requestCount = [&] {
            QFile requests(target + ".requests");
            if (!requests.open(QIODevice::ReadOnly))
                return 0;
            return int(requests.readAll().count('\n'));
        };
        QStringList messages;
        navigation.feedback = [&](auto message) { messages << message; };
        previousOpens = opens;
        navigation.prepare(&sourceEditor);
        QTest::qWait(100);
        check(requestCount() == 0, "background preparation does not send a definition query");
        navigation.go(&sourceEditor);
        navigation.go(&sourceEditor);
        check(await([&] { return opens == previousOpens + 1; }) && requestCount() == 1,
              "repeated activation promotes pending request without cancel or duplication");
        QElapsedTimer cachedLatency;
        cachedLatency.start();
        navigation.go(&sourceEditor);
        check(opens == previousOpens + 2 && requestCount() == 1,
              "ready target is reused synchronously without a server request");
        qInfo() << "cached activation ms" << cachedLatency.elapsed();
        check(messages.isEmpty(), "normal navigation does not emit routine progress or success messages");
        put(target, "\n\nint target(int); // changed dependency\n");
        navigation.go(&sourceEditor);
        check(await([&] { return opens == previousOpens + 3; }) && requestCount() == 2,
              "changed target invalidates cached location before watcher catches up");
        sourceEditor.code->append(" ");
        navigation.go(&sourceEditor);
        check(await([&] { return opens == previousOpens + 4; }) && requestCount() == 3,
              "draft change invalidates cached definition");
        navigation.filesChanged({{"helper.hpp", "old"}}, {{"helper.hpp", "new"}});
        navigation.go(&sourceEditor);
        check(await([&] { return opens == previousOpens + 5; }) && requestCount() == 4,
              "dependency notification invalidates cached definition");
        navigation.cancelRequests();
        byte = 10;
        x = sourceEditor.code->SendScintilla(QsciScintilla::SCI_POINTXFROMPOSITION, 0, byte);
        y = sourceEditor.code->SendScintilla(QsciScintilla::SCI_POINTYFROMPOSITION, 0, byte) + 6;
        move(Qt::ControlModifier, QPoint(x, y));
        check(await([&] { return requestCount() == 5; }) && highlighted(21) && highlighted(22) &&
                  opens == previousOpens + 5,
              "asynchronous semantic hover marks resolved token without opening target");
        QTest::qWait(50);
        sourceEditor.grab().save("/tmp/navigation-hover-symbol-native.png");
        QTest::mouseClick(sourceEditor.code->viewport(), Qt::LeftButton, Qt::ControlModifier, QPoint(x, y));
        check(opens == previousOpens + 6 && requestCount() == 5,
              "clicking highlighted symbol instantly uses hover result");
        QEvent deactivate(QEvent::WindowDeactivate);
        QApplication::sendEvent(&sourceEditor, &deactivate);
        check(!highlighted(21) && !highlighted(22), "window deactivation clears hover feedback");
        {
            Editor unsupported;
            unsupported.resize(600, 200);
            unsupported.show();
            unsupported.load(root + "/example.unknown", "unresolved_symbol", false);
            navigation.attach(&unsupported, root + "/example.unknown");
            int at = 4;
            QPoint point(unsupported.code->SendScintilla(QsciScintilla::SCI_POINTXFROMPOSITION, 0, at),
                         unsupported.code->SendScintilla(QsciScintilla::SCI_POINTYFROMPOSITION, 0, at) + 6);
            QMouseEvent event(QEvent::MouseMove, QPointF(point),
                              QPointF(unsupported.code->viewport()->mapToGlobal(point)), Qt::NoButton,
                              Qt::NoButton, Qt::ControlModifier);
            QApplication::sendEvent(unsupported.code->viewport(), &event);
            check(unsupported.code->SendScintilla(QsciScintilla::SCI_INDICATORVALUEAT, 21, at) &&
                      unsupported.code->SendScintilla(QsciScintilla::SCI_INDICATORVALUEAT, 22, at),
                  "unsupported language also gets immediate gesture feedback");
            QTest::qWait(150);
            check(unsupported.code->SendScintilla(QsciScintilla::SCI_INDICATORVALUEAT, 22, at),
                  "unavailable resolver does not remove hover feedback");
        }
        navigation.stop();
        QSettings().remove("navigation");
        qApp->setProperty("navigationSettingsRevision", 2);
        {
            QTemporaryDir outside;
            auto external = QFileInfo(outside.path()).canonicalFilePath() + "/dependency.hpp";
            put(external, "struct External {};\n");
            auto source = root + "/external.cpp";
            put(source, ("#include \"" + external + "\"\n").toUtf8());
            ProjectWindow project(root);
            project.show();
            project.open("external.cpp");
            auto nav = dynamic_cast<CodeNavigation *>(
                project.findChild<QObject *>("codeNavigation", Qt::FindDirectChildrenOnly));
            check(nav, "project navigation controller");
            auto editor = static_cast<Editor *>(project.tabs->currentWidget());
            editor->code->setCursorPosition(0, 14);
            nav->go(editor);
            auto dependency = static_cast<Editor *>(project.tabs->currentWidget());
            check(dependency != editor && dependency->code->isReadOnly() &&
                      dependency->property("navigationPath").toString() == external,
                  "external dependency opens read-only");
            nav->back(dependency);
            check(project.tabs->currentWidget() == editor, "project back restores source tab");
            nav->forward(editor);
            check(project.tabs->currentWidget() == dependency && project.tabs->count() == 2,
                  "project forward reuses dependency tab");
            QSet<QString> navigationCommands;
            for (auto action : shortcuts::commands(&project))
                if (action->property("commandId").toString().startsWith("navigation."))
                    navigationCommands.insert(action->property("commandId").toString());
            check(navigationCommands.size() == 5, "all navigation shortcuts registered for settings");
            project.stopProject();
        }
        if (argc > 1) {
            auto header = root + "/helper.hpp";
            put(header, "struct Thing {};\ninline int target(int value){return value;}\n");
            QString code =
                "#include \"helper.hpp\"\nint main(){const char*s=\"中文😀\";return target(42);}\n";
            put(file, code.toUtf8());
            auto cppProfile = navigation::builtinProfiles()[0];
            cppProfile.program = QString::fromLocal8Bit(argv[1]);
            cppProfile.arguments = {"--background-index=false", "--clang-tidy=false"};
            realServer(navigation::server(cppProfile, root), root, file, code, header, 1);
        }
        if (argc > 3) {
            auto python = root + "/main.py", helper = root + "/helper.py";
            put(helper, "def target(value):\n return value\n\nclass Thing:\n pass\n");
            QString code = "from helper import target\ns=\"中文😀\"; result=target(42)\n";
            put(python, code.toUtf8());
            auto profile = navigation::builtinProfiles()[1];
            profile.program = QString::fromLocal8Bit(argv[2]);
            profile.arguments = {QString::fromLocal8Bit(argv[3]), "--stdio"};
            auto resolved = navigation::server(profile, root);
            check(!resolved.program.isEmpty(), "Python runtime available");
            realServer(resolved, root, python, code, helper, 0);
        }
        if (argc > 4) {
            QTimer::singleShot(150, &app, [&] {
                auto dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
                if (dialog) {
                    dialog->grab().save(QString::fromLocal8Bit(argv[4]));
                    dialog->reject();
                }
            });
            navigation.configure();
        }
        check(await([&] { return !malformed.running(); }), "malformed server reaped");
        return 0;
    } catch (const std::exception &error) {
        qCritical() << error.what();
        return 1;
    }
}
