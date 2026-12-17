// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <QtCore>
namespace commitmessage {
struct Fields {QString type,scope,summary,body,breaking,issues;};
inline QString format(const Fields& fields){
    if(fields.summary.trimmed().isEmpty())return {};
    QString title=fields.type.trimmed();
    if(!fields.scope.trimmed().isEmpty())title+="("+fields.scope.trimmed()+")";
    if(!fields.breaking.trimmed().isEmpty())title+="!";
    title+=": "+fields.summary.trimmed();
    QStringList sections{title};if(!fields.body.trimmed().isEmpty())sections<<fields.body.trimmed();
    QStringList footers;if(!fields.breaking.trimmed().isEmpty())footers<<"BREAKING CHANGE: "+fields.breaking.trimmed();
    for(auto issue:fields.issues.split(QRegularExpression("[,;\\n]+"),Qt::SkipEmptyParts)){
        issue=issue.trimmed();if(issue.isEmpty())continue;
        if(QRegularExpression("^[0-9]+$").match(issue).hasMatch())issue.prepend('#');
        footers<<"Closes "+issue;
    }
    if(!footers.isEmpty())sections<<footers.join('\n');
    return sections.join("\n\n");
}
}
