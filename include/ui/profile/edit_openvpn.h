#pragma once

#include <QPointer>
#include <QWidget>
#include "include/global/OtpPasswordMode.hpp"
#include "profile_editor.h"
#include "ui_edit_openvpn.h"

class QComboBox;
class QLabel;
class QTimer;

QT_BEGIN_NAMESPACE
namespace Ui {
    class EditOpenVPN;
}
QT_END_NAMESPACE

class EditOpenVPN : public QWidget, public ProfileEditor {
    Q_OBJECT

public:
    explicit EditOpenVPN(QWidget *parent = nullptr);

    ~EditOpenVPN() override;

    void onStart(std::shared_ptr<Configs::Profile> _ent) override;

    bool onEnd() override;

    void bindValidation(Validation::Form &form) override;

    QList<QPair<QPushButton *, QString>> get_editor_cached() override;

    bool serverPortOptional() override;

    bool serverAddressOptional() override;

private:
    void editPem(QPushButton *button, const QString &title, QStringList &target);

    // The options the page does not show, as JSON; applied to the profile when the editor is accepted.
    void editAdvanced();

    // Writes this page's input: into the live profile on save, into a copy when checking.
    void saveInto(Configs::openvpn &outbound) const;

    std::shared_ptr<Configs::openvpn> withInput() const;

    // The OTP code's place in the login: shown while an OTP entry is bound, the password box then holds the password alone.
    void setupOtpMode();
    void onOtpBindingChanged();
    void onOtpModeChanged();
    void refreshOtpPreview();
    [[nodiscard]] bool otpBound() const;
    [[nodiscard]] Configs::OtpPasswordMode selectedOtpMode() const;

    // The Advanced editor and the PEM boxes change what the rules see without a focus-out.
    void revalidateInput();

    Ui::EditOpenVPN *ui;
    std::shared_ptr<Configs::Profile> ent;
    QPointer<Validation::Form> form;
    QList<QWidget *> checkedWidgets;

    QComboBox *otpMode = nullptr;
    QLabel *otpPreview = nullptr;
    QTimer *otpPreviewTimer = nullptr;
    // The mode the password box was last written for, so a mode switch can carry the text over.
    Configs::OtpPasswordMode shownOtpMode = Configs::OtpPasswordMode::Custom;
    bool shownOtpBound = false;

    struct {
        QStringList certificate;
        QStringList clientCertificate;
        QStringList clientKey;
        QStringList controlWrapKey;
    } CACHE;
};
