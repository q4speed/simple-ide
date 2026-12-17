// SPDX-License-Identifier: GPL-3.0-only
#include "commitguard.h"
namespace commitguard {
QProcessEnvironment Guard::environment() const {
    QProcessEnvironment env;
    env.insert("SIMPLE_IDE_EXPECTED_HEAD", expectedHead);
    env.insert("SIMPLE_IDE_EXPECTED_REF", expectedRef);
    env.insert("SIMPLE_IDE_EXPECTED_TREE", expectedTree);
    env.insert("SIMPLE_IDE_ORIGINAL_HOOKS", originalHooks);
    env.insert("SIMPLE_IDE_TRANSACTION_DIR", QFileInfo(resultFile).absolutePath());
    env.insert("SIMPLE_IDE_ORIGINAL_PARAMETERS", qEnvironmentVariable("GIT_CONFIG_PARAMETERS"));
    return env;
}
Guard prepare(const QString &root, const QString &directory, const QString &head, const QString &ref,
              const QString &tree) {
    Guard result;
    result.expectedHead = head;
    result.expectedRef = ref;
    result.expectedTree = tree;
    result.hooks = directory + "/hooks";
    result.resultFile = directory + "/committed-oid";
    auto version = gitprocess::execute(root, {"--version"}).text();
    auto match = QRegularExpression("(\\d+)\\.(\\d+)").match(version);
    if (!match.hasMatch() || match.captured(1).toInt() < 2 ||
        (match.captured(1) == "2" && match.captured(2).toInt() < 29)) {
        result.error = "安全 commit 需要 Git 2.29 或更新版本。";
        return result;
    }
    auto original = gitprocess::execute(root, {"rev-parse", "--git-path", "hooks"});
    if (original.code || !QDir().mkpath(result.hooks)) {
        result.error = "无法准备 Git 引用事务保护。";
        return result;
    }
    result.originalHooks = QDir(root).absoluteFilePath(original.text());
    const QByteArray restore = R"sh(
if [ -n "$SIMPLE_IDE_ORIGINAL_PARAMETERS" ]; then
    GIT_CONFIG_PARAMETERS=$SIMPLE_IDE_ORIGINAL_PARAMETERS; export GIT_CONFIG_PARAMETERS
else
    unset GIT_CONFIG_PARAMETERS
fi
)sh";
    for (auto name : {"pre-commit", "prepare-commit-msg", "commit-msg", "post-commit", "post-rewrite",
                      "reference-transaction"}) {
        QByteArray script = "#!/bin/sh\nset -eu\n";
        if (QByteArray(name) == "reference-transaction")
            script += R"sh(
input="$SIMPLE_IDE_TRANSACTION_DIR/refs.$$.input"
cat > "$input"
trap 'rm -f -- "$input"' EXIT
candidate=""
wanted=$SIMPLE_IDE_EXPECTED_REF
[ -n "$wanted" ] || wanted=HEAD
while read -r old new reference; do
    if [ "$reference" = "$wanted" ]; then candidate=$new; break; fi
done < "$input"
if [ "$1" = prepared ]; then
    current=$(git rev-parse --verify HEAD 2>/dev/null || :)
    reference=$(git symbolic-ref -q HEAD 2>/dev/null || :)
    if [ "$current" != "$SIMPLE_IDE_EXPECTED_HEAD" ] || [ "$reference" != "$SIMPLE_IDE_EXPECTED_REF" ]; then
        printf '%s\n' 'HEAD 或分支已变化，commit 已安全取消，请 Refresh 后重新核对。' >&2
        exit 1
    fi
    if [ -z "$candidate" ]; then printf '%s\n' 'Git 引用目标已变化，commit 已安全取消。' >&2; exit 1; fi
    candidate_tree=$(git rev-parse "$candidate^{tree}")
    if [ "$candidate_tree" != "$SIMPLE_IDE_EXPECTED_TREE" ]; then
        printf '%s\n' 'Git hook 修改了提交内容，commit 已安全取消，请 Refresh 后重新核对。' >&2
        exit 1
    fi
fi
)sh";
        script += restore;
        script += "original=\"$SIMPLE_IDE_ORIGINAL_HOOKS/" + QByteArray(name) + "\"\n";
        if (QByteArray(name) == "reference-transaction")
            script += R"sh(
if [ "$1" = committed ] && [ -n "$candidate" ]; then
    printf '%s\n' "$candidate" > "$SIMPLE_IDE_TRANSACTION_DIR/committed-oid"
fi
if [ -x "$original" ]; then "$original" "$@" < "$input" || exit $?; fi
)sh";
        else
            script += "if [ -x \"$original\" ]; then exec \"$original\" \"$@\"; fi\n";
        QFile file(result.hooks + "/" + name);
        if (!file.open(QIODevice::WriteOnly) || file.write(script) != script.size() ||
            !file.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner)) {
            result.error = "无法写入 Git 事务保护脚本。";
            return result;
        }
    }
    return result;
}
} // namespace commitguard
