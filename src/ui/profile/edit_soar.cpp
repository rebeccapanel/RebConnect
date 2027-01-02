#include "include/ui/profile/edit_soar.h"

#include "include/ui/utils/GuiUtils.hpp"
#include "include/ui/utils/ValidationForm.h"

EditSoar::EditSoar(QWidget *parent) : QWidget(parent), ui(new Ui::EditSoar) {
    ui->setupUi(this);
    ui->tcp->addItems(Configs::soarTcpModes);
    connect(ui->discovery, &QCheckBox::toggled, ui->country, &QWidget::setEnabled);
}

EditSoar::~EditSoar() {
    delete ui;
}

void EditSoar::onStart(std::shared_ptr<Configs::Profile> _ent) {
    this->ent = _ent;
    const auto outbound = this->ent->Soar();

    ui->zone->setText(outbound->zone);
    ui->public_key->setText(outbound->public_key);
    ui->resolvers->setPlainText(outbound->resolvers.join('\n'));
    ui->tcp->setCurrentText(outbound->tcp);
    ui->discovery->setChecked(outbound->discovery);
    ui->country->setEnabled(outbound->discovery);
    ui->country->setText(outbound->country);
    ui->safe_qname->setValue(outbound->safe_qname);
    ui->max_qname->setValue(outbound->max_qname);
    ui->hold->setText(outbound->hold);
    ui->max_inflight->setValue(outbound->max_inflight);
    ui->max_path_window->setValue(outbound->max_path_window);
    ui->max_answer->setValue(outbound->max_answer);
    ui->max_streams->setValue(outbound->max_streams);
}

bool EditSoar::onEnd() {
    const auto outbound = this->ent->Soar();

    outbound->zone = ui->zone->text().trimmed();
    outbound->public_key = ui->public_key->text().trimmed();
    outbound->resolvers.clear();
    for (const auto &line : ui->resolvers->toPlainText().split('\n')) {
        if (const auto trimmed = line.trimmed(); !trimmed.isEmpty()) outbound->resolvers << trimmed;
    }
    outbound->tcp = ui->tcp->currentText();
    outbound->discovery = ui->discovery->isChecked();
    outbound->country = ui->country->text().trimmed().toUpper();
    outbound->safe_qname = ui->safe_qname->value();
    outbound->max_qname = ui->max_qname->value();
    outbound->hold = ui->hold->text().trimmed();
    outbound->max_inflight = ui->max_inflight->value();
    outbound->max_path_window = ui->max_path_window->value();
    outbound->max_answer = ui->max_answer->value();
    outbound->max_streams = ui->max_streams->value();

    return true;
}

void EditSoar::bindValidation(Validation::Form &form) {
    form.bind(ui->public_key, [](const QString &text) { return Configs::Checks::SoarPublicKey(text); }, this).raw();
}
