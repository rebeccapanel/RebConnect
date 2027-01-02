#include "include/ui/profile/edit_slipstream.h"

#include "include/ui/utils/GuiUtils.hpp"
#include "include/ui/utils/ValidationForm.h"

namespace {
    QStringList slipstreamLines(const QPlainTextEdit *edit) {
        QStringList lines;
        for (const auto &line : edit->toPlainText().split('\n')) {
            if (const auto trimmed = line.trimmed(); !trimmed.isEmpty()) lines << trimmed;
        }
        return lines;
    }
}

EditSlipstream::EditSlipstream(QWidget *parent) : QWidget(parent), ui(new Ui::EditSlipstream) {
    ui->setupUi(this);
    ui->congestion_control->addItems(Configs::slipstreamCongestionModes);
    ui->socks_password->setEchoMode(QLineEdit::Password);
}

EditSlipstream::~EditSlipstream() {
    delete ui;
}

void EditSlipstream::onStart(std::shared_ptr<Configs::Profile> _ent) {
    this->ent = _ent;
    const auto outbound = this->ent->Slipstream();

    ui->domain->setText(outbound->domain);
    ui->resolvers->setPlainText(outbound->resolvers.join('\n'));
    ui->authoritative->setPlainText(outbound->authoritative.join('\n'));
    ui->socks_username->setText(outbound->socks_username);
    ui->socks_password->setText(outbound->socks_password);
    ui->cert_path->setText(outbound->cert_path);
    ui->congestion_control->setCurrentText(outbound->congestion_control);
    ui->keep_alive_interval->setValue(outbound->keep_alive_interval);
    ui->local_port->setValue(outbound->socksPort);
    ui->gso->setChecked(outbound->gso);
}

bool EditSlipstream::onEnd() {
    const auto outbound = this->ent->Slipstream();

    outbound->domain = ui->domain->text().trimmed();
    outbound->resolvers = slipstreamLines(ui->resolvers);
    outbound->authoritative = slipstreamLines(ui->authoritative);
    outbound->socks_username = ui->socks_username->text();
    outbound->socks_password = ui->socks_password->text();
    outbound->cert_path = ui->cert_path->text().trimmed();
    outbound->congestion_control = ui->congestion_control->currentText();
    outbound->keep_alive_interval = ui->keep_alive_interval->value();
    outbound->socksPort = ui->local_port->value();
    outbound->gso = ui->gso->isChecked();

    return true;
}

void EditSlipstream::bindValidation(Validation::Form &) {
}
