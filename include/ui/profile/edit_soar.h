#pragma once

#include <QWidget>
#include "profile_editor.h"
#include "ui_edit_soar.h"

QT_BEGIN_NAMESPACE
namespace Ui {
    class EditSoar;
}
QT_END_NAMESPACE

class EditSoar : public QWidget, public ProfileEditor {
    Q_OBJECT

public:
    explicit EditSoar(QWidget *parent = nullptr);

    ~EditSoar() override;

    void onStart(std::shared_ptr<Configs::Profile> _ent) override;

    bool onEnd() override;

    void bindValidation(Validation::Form &form) override;

private:
    Ui::EditSoar *ui;
    std::shared_ptr<Configs::Profile> ent;
};
