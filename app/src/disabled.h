#pragma once
#include <QDialog>

// This screen has no OrigamiClient. Opening it must not activate origamid.
class DisabledDialog final : public QDialog {
    Q_OBJECT
public:
    explicit DisabledDialog(bool advanced = false);
private:
    void removeInstallation();
    bool busy = false;
protected:
    void reject() override;
};
