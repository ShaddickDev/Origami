#pragma once

#include "chrome.h"

class Ink;
class OrigamiClient;
class PaperButton;

// Whether Origami Liquid is there for liquid glass: built for the running
// Hyprland, not built, or built for another one (then it pauses itself and
// glass shows as a bright frost). A rebuild is offered where one can be done
// here, and what's missing is named where it can't.
class LiquidCard : public Card {
    Q_OBJECT

public:
    explicit LiquidCard(OrigamiClient *client, QWidget *parent = nullptr);
    QString text() const;
    PaperButton *rebuild() const { return m_rebuild; }

signals:
    void said(const QString &message, bool problem);

private:
    void refresh();

    OrigamiClient *m_client;
    Ink *m_title, *m_about;
    PaperButton *m_rebuild;
};
