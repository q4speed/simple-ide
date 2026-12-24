// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <QtWidgets>
#include "theme.h"
enum class Activity { Files, History, Run, Settings, Split, LocateFile, ExpandAll, CollapseAll, Source, Preview, Branch, Refresh, CommitMessage, Debug, Stop, Continue, StepOver, Clear, Terminal, Json, NewSession, Count };
inline QIcon activityIcon(Activity kind) {
    static const QHash<Activity, QIcon> icons{
        {Activity::Files, QIcon(":/icons/actions/files.svg")},
        {Activity::History, QIcon(":/icons/actions/history.svg")},
        {Activity::Run, QIcon(":/icons/actions/run.svg")},
        {Activity::Settings, QIcon(":/icons/actions/settings.svg")},
        {Activity::Split, QIcon(":/icons/actions/split.svg")},
        {Activity::LocateFile, QIcon(":/icons/actions/locate-file.svg")},
        {Activity::ExpandAll, QIcon(":/icons/actions/expand-all.svg")},
        {Activity::CollapseAll, QIcon(":/icons/actions/collapse-all.svg")},
        {Activity::Source, QIcon(":/icons/actions/source.svg")},
        {Activity::Preview, QIcon(":/icons/actions/preview.svg")},
        {Activity::Branch, QIcon(":/icons/actions/branch.svg")},
        {Activity::Refresh, QIcon(":/icons/actions/refresh.svg")},
        {Activity::CommitMessage, QIcon(":/icons/actions/commit-message.svg")},
        {Activity::Debug, QIcon(":/icons/actions/debug.svg")},
        {Activity::Stop, QIcon(":/icons/actions/stop.svg")},
        {Activity::Continue, QIcon(":/icons/actions/continue.svg")},
        {Activity::StepOver, QIcon(":/icons/actions/step-over.svg")},
        {Activity::Clear, QIcon(":/icons/actions/clear.svg")},
        {Activity::Terminal, QIcon(":/icons/actions/terminal.svg")},
        {Activity::Json, QIcon(":/icons/actions/json.svg")},
        {Activity::NewSession, QIcon(":/icons/actions/new-session.svg")},
    };
    return icons.value(kind);
}
