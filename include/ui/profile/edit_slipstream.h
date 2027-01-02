#pragma once

#include <QWidget>
#include "profile_editor.h"
#include "ui_edit_slipstream.h"

QT_BEGIN_NAMESPACE
namespace Ui {
    class EditSlipstream;
}
QT_END_NAMESPACE

class EditSlipstream : public QWidget, public ProfileEditor {
    Q_OBJECT

public:
    explicit EditSlipstream(QWidget *parent = nullptr);

    ~EditSlipstream() override;

    void onStart(std::shared_ptr<Configs::Profile> _ent) override;

    bool onEnd() override;

    void bindValidation(Validation::Form &form) override;

private:
    Ui::EditSlipstream *ui;
    std::shared_ptr<Configs::Profile> ent;
};
