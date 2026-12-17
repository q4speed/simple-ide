// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <QtCore>
namespace clonerequest {
inline bool scp(const QString& value){return QRegularExpression(R"(^[\w.-]+@(?:\[[^\]]+\]|[\w.-]+):[^\s]+$)").match(value).hasMatch();}
inline QString name(QString value){
    value=value.trimmed();QString path=scp(value)?value.mid(value.indexOf(':')+1):QUrl(value).path();while(path.endsWith('/'))path.chop(1);
    auto result=QUrl::fromPercentEncoding(path.section('/',-1).toUtf8());if(result.endsWith(".git",Qt::CaseInsensitive))result.chop(4);
    result.replace(QRegularExpression(R"([<>:"/\\|?*\x00-\x1f])"),"-");return result.isEmpty()||result=="."||result==".."?QString("repository"):result;
}
inline QString error(const QString& address,const QString& directory){
    auto url=address.trimmed();if(url.isEmpty())return "请输入仓库 URL。";
    if(!scp(url)){QUrl parsed(url,QUrl::StrictMode);auto scheme=parsed.scheme().toLower();if(!parsed.isValid()||!QStringList{"https","http","ssh","git","file"}.contains(scheme)||(scheme!="file"&&parsed.host().isEmpty())||parsed.path().isEmpty()||parsed.path()=="/")return "请输入有效的 HTTPS、SSH 或 Git 仓库 URL。";}
    if(directory.trimmed().isEmpty())return "请选择本地目标目录。";if(!QDir::isAbsolutePath(directory))return "目标目录须使用绝对路径。";
    QFileInfo info(QDir::cleanPath(directory));if(info.isSymLink())return "目标目录不能是符号链接。";
    if(info.exists()&&(!info.isDir()||!QDir(info.filePath()).isEmpty()))return "目标目录已存在且非空，请选择其他目录。";
    auto parent=info.dir();if(!parent.exists())return "目标目录的父目录不存在。";if(!QFileInfo(parent.absolutePath()).isWritable())return "目标目录的父目录不可写。";return {};
}
inline QStringList arguments(const QString& url,const QString& directory,bool shallow,int depth){QStringList args{"clone"};if(shallow)args<<"--depth"<<QString::number(depth);args<<"--"<<url.trimmed()<<QDir::cleanPath(directory);return args;}
}
