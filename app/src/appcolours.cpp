#include "appcolours.h"

#include <QMouseEvent>
#include <QPainter>
#include <QRegularExpression>
#include <QtMath>

#include "origamiclient.h"
#include "settings.h"
#include "style.h"

static const qreal kRow = 48, kDot = 24, kDotGap = 8, kLabel = 110, kField = 104;
static const int kMaxSwatches = 10;

QStringList AppColours::keys() { return {"apps.background", "apps.foreground", "apps.accent"}; }

static QString rowLabel(int row) {
    switch (row) {
    case 0:
        return AppColours::tr("Background");
    case 1:
        return AppColours::tr("Text");
    default:
        return AppColours::tr("Accent");
    }
}

AppColours::AppColours(Settings *settings, OrigamiClient *client, QWidget *parent)
    : Tactile(parent), m_settings(settings), m_client(client) {
    setMouseTracking(true);
    for (int row = 0; row < 3; ++row) {
        auto *f = new QLineEdit(this);
        f->setPlaceholderText(tr("#rrggbb"));
        f->setMaxLength(7);
        f->setAccessibleName(rowLabel(row));
        connect(f, &QLineEdit::textEdited, this, [this, row](const QString &text) {
            static const QRegularExpression hex("^#[0-9a-fA-F]{6}$");
            const QString t = text.trimmed();
            if (t.isEmpty())
                m_settings->set(keys()[row], QString());
            else if (hex.match(t).hasMatch())
                m_settings->set(keys()[row], t.toLower());
        });
        m_fields.append(f);
    }
    const auto restyle = [this] {
        const Style &st = Style::get();
        for (QLineEdit *f : m_fields) {
            f->setFont(st.font(13));
            f->setStyleSheet(QStringLiteral("QLineEdit { background: %1; color: %2; border: 1px solid %3; border-radius: %4px;"
                                            " padding: 4px 8px; selection-background-color: %5; }")
                                 .arg(st.paper().name(), st.ink().name(), st.line().name())
                                 .arg(qMin<qreal>(6, st.radius()))
                                 .arg(st.accent().name()));
        }
        update();
    };
    restyle();
    connect(&Style::get(), &Style::changed, this, restyle);
    connect(settings, &Settings::changed, this, [this](const QString &key) {
        if (keys().contains(key))
            showValues();
    });
    connect(client, &OrigamiClient::themesChanged, this, [this] { update(); });
    showValues();
}

QSize AppColours::sizeHint() const { return QSize(int(kLabel + (kMaxSwatches + 1) * (kDot + kDotGap) + kField + 24), int(3 * kRow + 30)); }

static qreal luminance(const QColor &c) {
    const auto lin = [](qreal v) { return v <= 0.03928 ? v / 12.92 : qPow((v + 0.055) / 1.055, 2.4); };
    return 0.2126 * lin(c.redF()) + 0.7152 * lin(c.greenF()) + 0.0722 * lin(c.blueF());
}

qreal AppColours::contrast() const {
    const QColor bg = chosen(0).isValid() ? chosen(0) : themes(0);
    const QColor fg = chosen(1).isValid() ? chosen(1) : themes(1);
    const qreal a = luminance(bg), b = luminance(fg);
    return (qMax(a, b) + 0.05) / (qMin(a, b) + 0.05);
}

QList<QColor> AppColours::swatches() const {
    QList<QColor> out;
    for (const auto &t : m_client->themes().list) {
        if (!t.current)
            continue;
        for (const char *k : {"background", "foreground", "accent", "selection", "red", "orange", "yellow", "green", "cyan",
                                 "blue", "magenta", "lighter_background", "dark_background", "muted"}) {
            const QColor c = t.color(k);
            if (c.isValid() && !out.contains(c) && out.size() < kMaxSwatches)
                out.append(c);
        }
    }
    return out;
}

int AppColours::shown() const {
    const qreal room = width() - kLabel - kField - 12;
    const int fits = qMax(1, int((room + kDotGap) / (kDot + kDotGap)));
    return qMin(fits, int(swatches().size()) + 1);
}

QColor AppColours::themes(int row) const {
    const Style &st = Style::get();
    for (const auto &t : m_client->themes().list)
        if (t.current)
            return t.color(row == 0 ? "background" : row == 1 ? "foreground" : "accent",
                           row == 0 ? st.paper() : row == 1 ? st.ink() : st.accent());
    return row == 0 ? st.paper() : row == 1 ? st.ink() : st.accent();
}

QColor AppColours::chosen(int row) const {
    const QColor c(m_settings->text(keys()[row]));
    return c.isValid() ? c : QColor();
}

QRectF AppColours::swatchRect(int row, int index) const {
    qreal x = kLabel + index * (kDot + kDotGap);
    if (isRightToLeft())
        x = width() - x - kDot;
    return QRectF(x, row * kRow + (kRow - kDot) / 2, kDot, kDot);
}

void AppColours::resizeEvent(QResizeEvent *event) {
    Tactile::resizeEvent(event);
    place();
}

void AppColours::place() {
    for (int row = 0; row < m_fields.size(); ++row) {
        const int h = 32;
        const int x = isRightToLeft() ? 0 : int(width() - kField);
        m_fields[row]->setGeometry(x, int(row * kRow + (kRow - h) / 2), int(kField), h);
    }
}

void AppColours::showValues() {
    for (int row = 0; row < m_fields.size(); ++row)
        if (!m_fields[row]->hasFocus())
            m_fields[row]->setText(m_settings->text(keys()[row]));
    update();
}

void AppColours::paintEvent(QPaintEvent *) {
    const Style &st = Style::get();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QList<QColor> list = swatches();
    for (int row = 0; row < 3; ++row) {
        p.setPen(st.ink());
        p.setFont(st.font(13, QFont::DemiBold));
        const QRectF label(isRightToLeft() ? width() - kLabel + 10 : 0, row * kRow, kLabel - 10, kRow);
        p.drawText(label, Qt::AlignVCenter | (isRightToLeft() ? Qt::AlignRight : Qt::AlignLeft), rowLabel(row));
        const QColor picked = chosen(row);
        // The theme's own first, then the theme's colours, as far as they fit.
        for (int i = 0; i < shown(); ++i) {
            const QRectF r = swatchRect(row, i);
            const QColor c = i == 0 ? themes(row) : list[i - 1];
            const bool on = i == 0 ? !picked.isValid() : picked == c;
            const bool hot = m_hot == QPoint(i, row);
            p.setPen(QPen(st.line(), 1));
            p.setBrush(c);
            p.drawEllipse(r.adjusted(3, 3, -3, -3));
            if (i == 0) {
                // The theme's own: a small fold mark over it.
                QPen pen(c.lightnessF() > 0.5 ? QColor(0, 0, 0, 140) : QColor(255, 255, 255, 170), 1.4);
                p.setPen(pen);
                p.drawLine(QPointF(r.left() + 8, r.bottom() - 8), QPointF(r.right() - 8, r.top() + 8));
            }
            if (on || hot) {
                p.setPen(QPen(on ? st.accent() : st.inkSoft(), on ? 2 : 1));
                p.setBrush(Qt::NoBrush);
                p.drawEllipse(r);
            }
        }
    }
    // Text you can't read is worth a word, though it's still yours to pick.
    if (contrast() < 3) {
        p.setPen(st.inkSoft());
        p.setFont(st.font(12));
        p.drawText(QRectF(0, 3 * kRow, width(), 24), Qt::AlignVCenter | (isRightToLeft() ? Qt::AlignRight : Qt::AlignLeft),
                   tr("The text and the background are close: apps may be hard to read."));
    }
}

void AppColours::mouseMoveEvent(QMouseEvent *event) {
    QPoint hot(-1, -1);
    const int n = shown();
    for (int row = 0; row < 3; ++row)
        for (int i = 0; i < n; ++i)
            if (swatchRect(row, i).contains(event->position()))
                hot = QPoint(i, row);
    if (hot != m_hot) {
        m_hot = hot;
        setCursor(hot.x() >= 0 ? Qt::PointingHandCursor : Qt::ArrowCursor);
        update();
    }
}

void AppColours::mouseReleaseEvent(QMouseEvent *event) {
    const QList<QColor> list = swatches();
    for (int row = 0; row < 3; ++row)
        for (int i = 0; i < shown(); ++i)
            if (swatchRect(row, i).contains(event->position())) {
                m_settings->set(keys()[row], i == 0 ? QString() : list[i - 1].name());
                return;
            }
}
