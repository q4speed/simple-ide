#include "searchpanel.h"

namespace {
class SearchResultDelegate final : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;
    void paint(QPainter* painter,const QStyleOptionViewItem& option,const QModelIndex& index) const override {
        if(!index.parent().isValid()){
            QStyledItemDelegate::paint(painter,option,index);return;
        }
        QStyleOptionViewItem base(option);initStyleOption(&base,index);
        auto text=base.text;base.text.clear();
        auto style=base.widget?base.widget->style():QApplication::style();
        style->drawControl(QStyle::CE_ItemViewItem,&base,painter,base.widget);
        auto rect=style->subElementRect(QStyle::SE_ItemViewItemText,&base,base.widget).adjusted(3,0,-3,0);
        QTextLayout layout(text,base.font);
        QTextOption noWrap;noWrap.setWrapMode(QTextOption::NoWrap);layout.setTextOption(noWrap);
        QTextCharFormat body;body.setForeground(QColor("#d2d8e0"));
        QTextCharFormat lineNumber;lineNumber.setForeground(QColor("#85919e"));
        QTextCharFormat hit;hit.setForeground(QColor("#201c12"));hit.setBackground(QColor("#d9b66b"));hit.setFontWeight(QFont::DemiBold);
        QList<QTextLayout::FormatRange> formats{{0,int(text.size()),body},{0,index.data(Qt::UserRole+3).toInt(),lineNumber}};
        auto offset=index.data(Qt::UserRole+4).toInt();auto length=index.data(Qt::UserRole+5).toInt();
        if(length>0)formats.append({offset,length,hit});
        layout.setFormats(formats);layout.beginLayout();auto line=layout.createLine();line.setLineWidth(qMax(0,rect.width()));layout.endLayout();
        painter->save();painter->setClipRect(rect);
        layout.draw(painter,QPointF(rect.left(),rect.top()+(rect.height()-line.height())/2));
        painter->restore();
    }
};
}


SearchPanel::SearchPanel() {
    auto layout = new QVBoxLayout(this);
    layout->setContentsMargins(10,8,10,8);
    layout->setSpacing(8);
    auto header=new QHBoxLayout;
    auto title=new QLabel("在文件中查找");title->setProperty("role","heading");
    header->addWidget(title);
    status=new QLabel;status->setProperty("role","muted");header->addWidget(status,1);
    auto maskLabel=new QLabel("文件");header->addWidget(maskLabel);
    extensions=new QLineEdit;extensions->setObjectName("mask");
    extensions->setPlaceholderText("所有类型");extensions->setMaximumWidth(180);
    extensions->setToolTip("文件过滤：*.cpp, *.h 或 .py；留空搜索所有类型");
    extensions->setAccessibleName("文件扩展名过滤");header->addWidget(extensions);
    layout->addLayout(header);
    auto queryRow=new QHBoxLayout;queryRow->setSpacing(4);
    input = new QLineEdit;
    input->setClearButtonEnabled(true);
    input->setPlaceholderText("搜索");
    input->setObjectName("query");queryRow->addWidget(input,1);
    auto toggle=[this,queryRow](const QString& text,const QString& id,const QString& hint){
        auto button=new QToolButton;button->setText(text);button->setObjectName(id);
        button->setCheckable(true);button->setAutoRaise(true);
        button->setFixedSize(32,30);button->setToolTip(hint);button->setAccessibleName(hint);
        queryRow->addWidget(button);return button;
    };
    caseSensitive=toggle("Aa","case","区分大小写");
    wholeWord=toggle("W","word","整词匹配：user 不匹配 username");
    regex=toggle(".*","regex","使用正则表达式");
    layout->addLayout(queryRow);
    auto scopeRow=new QHBoxLayout;scopeRow->setSpacing(6);
    range=new QComboBox;range->setObjectName("range");
    range->addItems({"项目","目录"});
    range->setToolTip("搜索范围");range->setAccessibleName("搜索范围");
    scopeRow->addWidget(range);
    folder=new QLineEdit;folder->setObjectName("folder");
    folder->setPlaceholderText("项目内相对目录");
    folder->setToolTip("包含该目录及其全部子目录");
    folder->hide();scopeRow->addWidget(folder,1);scopeRow->addStretch();
    layout->addLayout(scopeRow);
    QSettings prefs;
    caseSensitive->setChecked(prefs.value("search/case",false).toBool());
    regex->setChecked(prefs.value("search/regex",false).toBool());
    wholeWord->setChecked(prefs.value("search/word",false).toBool());
    extensions->setText(prefs.value("search/mask").toString());

    results = new QTreeWidget;
    results->setHeaderHidden(true);
    results->setUniformRowHeights(true);
    results->setItemDelegate(new SearchResultDelegate(results));
    layout->addWidget(results);
    debounce.setInterval(240);
    debounce.setSingleShot(true);
    connect(input, &QLineEdit::textChanged, this, [this] {
        if (cancel)
            cancel->store(true);
        results->clear();
        status->clear();
        debounce.start();
    });
    for(auto box:{caseSensitive,regex,wholeWord})connect(box,&QToolButton::toggled,this,[this]{if(cancel)cancel->store(true);results->clear();debounce.start();});
    for(auto edit:{folder,extensions})connect(edit,&QLineEdit::textChanged,this,[this]{if(cancel)cancel->store(true);results->clear();debounce.start();});
    connect(range,&QComboBox::currentIndexChanged,this,[this](int index){
        folder->setVisible(index!=0);folder->setReadOnly(false);
        if(index==1)folder->setText(currentFolder);
        if(index==0)folder->clear();
        if(cancel)cancel->store(true);results->clear();debounce.start();
    });
    connect(&debounce, &QTimer::timeout, this, [this] { search(); });
    connect(input, &QLineEdit::returnPressed, this, [this] {
        debounce.stop();
        search();
    });
    auto open = [this](QTreeWidgetItem *item, int) {
        if (item->parent() && jump)
            jump(item->parent()->text(0), item->data(0, Qt::UserRole).toInt(),
                 item->data(0, Qt::UserRole + 1).toInt(), item->data(0,Qt::UserRole+2).toString());
    };
    connect(results, &QTreeWidget::itemClicked, this, open);
    connect(results, &QTreeWidget::itemActivated, this, open);
}
void SearchPanel::focusSearch() {
    input->setFocus();
    input->selectAll();
}
void SearchPanel::setFolder(QString path,bool selectDirectory){
    currentFolder=std::move(path);
    if(selectDirectory)range->setCurrentIndex(1);
    if(range->currentIndex()==1)folder->setText(currentFolder);
    range->setItemData(1,currentFolder.isEmpty()?"项目根目录":currentFolder,Qt::ToolTipRole);
}
void SearchPanel::reset() {
    if (cancel)
        cancel->store(true);
    input->clear();
    results->clear();
    status->clear();
    debounce.stop();
}
void SearchPanel::search() {
    if (cancel)
        cancel->store(true);
    results->clear();
    auto query = input->text();
    if (query.isEmpty() || !scope) {
        status->clear();
        return;
    }
    auto job = std::make_shared<std::atomic_bool>(false);
    cancel = job;
    auto relative=range->currentIndex()==0?QString{}:QDir::cleanPath(folder->text().trimmed());
    if(relative==".")relative.clear();
    if(QDir::isAbsolutePath(relative)||relative==".."||relative.startsWith("../")){
        status->setText("请选择项目内的相对目录");return;
    }
    auto pattern=regex->isChecked()?query:QRegularExpression::escape(query);
    if(regex->isChecked()&&!QRegularExpression(pattern).isValid()){
        status->setText("正则表达式错误："+QRegularExpression(pattern).errorString());return;
    }
    if(wholeWord->isChecked())pattern="(?<![\\p{L}\\p{N}_])(?:"+pattern+")(?![\\p{L}\\p{N}_])";
    QRegularExpression::PatternOptions flags=QRegularExpression::UseUnicodePropertiesOption;
    if(!caseSensitive->isChecked())flags|=QRegularExpression::CaseInsensitiveOption;
    QRegularExpression expression(pattern,flags);
    if(!expression.isValid()){status->setText("正则表达式错误："+expression.errorString());return;}
    QList<QRegularExpression> masks;
    for(auto mask:extensions->text().split(QRegularExpression("[,;\\s]+"),Qt::SkipEmptyParts)){
        if(mask.startsWith('.'))mask.prepend('*');
        masks<<QRegularExpression(QRegularExpression::wildcardToRegularExpression(mask),QRegularExpression::CaseInsensitiveOption);
    }
    QSettings prefs;prefs.setValue("search/case",caseSensitive->isChecked());prefs.setValue("search/regex",regex->isChecked());prefs.setValue("search/word",wholeWord->isChecked());prefs.setValue("search/mask",extensions->text());
    status->setText("正在搜索…");
    auto w = new QFutureWatcher<QList<LineMatch>>(this);
    connect(w, &QFutureWatcherBase::finished, this, [this, w, job] {
        w->deleteLater();
        if (job->load())
            return;
        auto matches = w->result();
        QTreeWidgetItem *group = nullptr;
        for (auto &hit : matches) {
            if (!group || group->text(0) != hit.path) {
                group = new QTreeWidgetItem(results, {hit.path});
                group->setForeground(0,QColor("#8dbbed"));
                auto font=group->font(0);font.setWeight(QFont::DemiBold);group->setFont(0,font);
                group->setToolTip(0,hit.path);
                group->setExpanded(true);
            }
            auto prefix=QString::number(hit.row+1)+"   ";
            auto item=new QTreeWidgetItem(group,{prefix+hit.preview});
            item->setToolTip(0,hit.preview);
            item->setData(0,Qt::UserRole+3,prefix.size());
            item->setData(0,Qt::UserRole+4,prefix.size()+hit.previewOffset);
            item->setData(0,Qt::UserRole+5,qMin(hit.matched.size(),hit.preview.size()-hit.previewOffset));
            item->setData(0, Qt::UserRole, hit.row);
            item->setData(0, Qt::UserRole + 1, hit.column);item->setData(0,Qt::UserRole+2,hit.matched);
        }
        status->setText(matches.size() == 500 ? "显示前 500 处匹配"
                                              : QString("%1 处匹配 · %2 个文件").arg(matches.size()).arg(results->topLevelItemCount()));
    });
    w->setFuture(QtConcurrent::run([data = scope(), expression, relative, masks, job] {
        QList<LineMatch> hits;
        for (auto &path : data.files) {
            if (job->load())
                break;
            if(!relative.isEmpty()&&!path.startsWith(relative+"/"))continue;
            if(!masks.isEmpty()){
                bool accepted=false;for(auto& mask:masks)if(mask.match(QFileInfo(path).fileName()).hasMatch()){accepted=true;break;}
                if(!accepted)continue;
            }
            QString body;
            if (data.drafts.contains(path))
                body = data.drafts.value(path);
            else {
                QFile file(QDir(data.root).filePath(path));
                if (QFileInfo(file).isSymLink() || !file.open(QIODevice::ReadOnly) ||
                    file.size() > 16 * 1024 * 1024)
                    continue;
                auto bytes = file.readAll();
                if (bytes.contains('\0'))
                    continue;
                body = QString::fromUtf8(bytes);
            }
            qsizetype offset = 0;
            int line = 0;
            while (offset < body.size() && !job->load()) {
                auto end = body.indexOf('\n', offset);
                if (end < 0)
                    end = body.size();
                auto text = QStringView(body).mid(offset, end - offset);
                auto matches=expression.globalMatch(text.toString());
                while(matches.hasNext()&&!job->load()){
                    auto match=matches.next();auto pos=match.capturedStart();
                    auto start=qMax<qsizetype>(0,pos-40);
                    auto preview=text.mid(start,qMax<qsizetype>(160,pos-start+match.capturedLength())).toString();
                    hits.append({path,preview,match.captured(),line,int(pos),int(pos-start)});
                    if(hits.size()==500)return hits;
                }
                offset = end + 1;
                ++line;
            }
        }
        return hits;
    }));
}
