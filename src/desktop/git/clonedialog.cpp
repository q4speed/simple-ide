// SPDX-License-Identifier: GPL-3.0-only
#include "common/dialogui.h"
#include "gitui.h"
#include "clonerequest.h"
#include "common/theme.h"
#include "common/treeappearance.h"
namespace {
class CloneDialog final:public QDialog {
    QComboBox* url;QLineEdit* directory;QCheckBox* shallow;QSpinBox* depth;QLabel* validation;
    QPushButton *submit,*cancel;QWidget* inputs;QString base;bool manual=false,busy=false;
    void update(){if(!manual)directory->setText(url->currentText().trimmed().isEmpty()?base:QDir(base).filePath(clonerequest::name(url->currentText())));auto error=clonerequest::error(url->currentText(),directory->text().trimmed());validation->setText(url->currentText().trimmed().isEmpty()?"支持 HTTPS 与 SSH，包括 git@host:group/repo.git。":error);submit->setEnabled(error.isEmpty()&&!busy);depth->setEnabled(shallow->isChecked());}
    void start(){
        auto address=url->currentText().trimmed(),dest=QDir::cleanPath(directory->text().trimmed());auto error=clonerequest::error(address,dest);
        if(!error.isEmpty()){validation->setText(error);submit->setEnabled(false);return;}
        busy=true;inputs->setEnabled(false);submit->setEnabled(false);cancel->setEnabled(false);
        auto result=gitui::runOperation(this,QFileInfo(dest).dir().absolutePath(),"clone",clonerequest::arguments(address,dest,shallow->isChecked(),depth->value()));
        busy=false;inputs->setEnabled(true);cancel->setEnabled(true);
        if(result.code){update();validation->setText("clone 未完成。详情可在系统消息查看；若目标目录已有内容，请更换目录后重试。");return;}
        QSettings settings;settings.setValue("clone/parent",QFileInfo(dest).dir().absolutePath());
        // Do not keep HTTP credentials in the URL picker.
        if(QUrl(address).password().isEmpty()&&(!(QUrl(address).scheme()=="https"||QUrl(address).scheme()=="http")||QUrl(address).userInfo().isEmpty())){auto recent=settings.value("clone/urls").toStringList();recent.removeAll(address);recent.prepend(address);while(recent.size()>10)recent.removeLast();settings.setValue("clone/urls",recent);}
        destination=dest;accept();
    }
    void reject()override{if(!busy)QDialog::reject();}
public:
    QString destination;
    explicit CloneDialog(QWidget* parent):QDialog(parent){
        setObjectName("cloneDialog");setWindowTitle("clone");resize(700,330);setMinimumWidth(600);
        QSettings settings;base=settings.value("clone/parent").toString();if(!QFileInfo(base).isDir()){auto workspace=settings.value("workspace").toString();base=QFileInfo(workspace).isDir()?QFileInfo(workspace).dir().absolutePath():QDir::homePath();}
        auto outer=new QVBoxLayout(this);dialogui::arrange(outer);inputs=new QWidget;auto form=new QFormLayout(inputs);form->setContentsMargins(0,0,0,0);form->setHorizontalSpacing(18);form->setVerticalSpacing(16);
        auto kind=new QLabel("Git");form->addRow("Version control",kind);
        url=new QComboBox;url->setObjectName("cloneUrl");url->setEditable(true);url->setInsertPolicy(QComboBox::NoInsert);url->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);url->setMinimumContentsLength(28);url->addItems(settings.value("clone/urls").toStringList());url->setCurrentIndex(-1);url->lineEdit()->setPlaceholderText("https://host/group/repo.git 或 git@host:group/repo.git");url->lineEdit()->setClearButtonEnabled(true);form->addRow("URL",url);
        auto target=new QWidget;auto targetRow=new QHBoxLayout(target);targetRow->setContentsMargins(0,0,0,0);targetRow->setSpacing(6);directory=new QLineEdit;directory->setObjectName("cloneDirectory");directory->setToolTip("clone 后项目的完整目录路径，可手动修改");targetRow->addWidget(directory,1);
        auto browse=new QToolButton;browse->setObjectName("cloneBrowse");browse->setIcon(projectIcon({},true));browse->setToolTip("选择存放项目的父目录");browse->setAccessibleName("选择目录");targetRow->addWidget(browse);form->addRow("Directory",target);
        auto options=new QWidget;auto row=new QHBoxLayout(options);row->setContentsMargins(0,0,0,0);row->setSpacing(10);
        shallow=new QCheckBox("Shallow clone");shallow->setObjectName("cloneShallow");shallow->setToolTip("使用 --depth，仅下载指定深度的历史；默认完整 clone。");row->addWidget(shallow);
        depth=new QSpinBox;depth->setObjectName("cloneDepth");depth->setRange(1,1000000);depth->setValue(1);depth->setMaximumWidth(110);row->addWidget(depth);row->addWidget(new QLabel("commits"));row->addStretch();form->addRow("",options);
        outer->addWidget(inputs);validation=new QLabel;validation->setObjectName("cloneValidation");validation->setProperty("role","muted");validation->setWordWrap(true);outer->addWidget(validation);outer->addStretch();
        auto buttons = dialogui::actions(*this, outer, "clone", "cloneSubmit");
        cancel = buttons.cancel;
        submit = buttons.primary;
        submit->setDefault(true);
        connect(submit,&QPushButton::clicked,this,[this]{start();});
        connect(url,&QComboBox::currentTextChanged,this,[this]{update();});connect(directory,&QLineEdit::textEdited,this,[this]{manual=true;update();});connect(shallow,&QCheckBox::toggled,this,[this]{update();});
        connect(browse,&QToolButton::clicked,this,[this]{auto folder=QFileDialog::getExistingDirectory(this,"选择存放项目的父目录",QFileInfo(directory->text()).dir().absolutePath());if(folder.isEmpty())return;base=folder;manual=false;update();});
        update();url->setFocus();
    }
};
}
QString gitui::clone(QWidget* parent){CloneDialog dialog(parent);dialog.exec();return dialog.destination;}
