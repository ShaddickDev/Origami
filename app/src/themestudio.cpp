#include "themestudio.h"

#include <QColor>
#include <QColorDialog>
#include <QFileDialog>
#include <QFileInfo>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLineEdit>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPointer>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QVBoxLayout>
#include <QtMath>

#include "chrome.h"
#include "displaymanager.h"
#include "home.h"
#include "prismmark.h"
#include "style.h"
#include "theme.h"

namespace {

qreal channelLum(int c) {
    const qreal v = c / 255.0;
    return v <= 0.03928 ? v / 12.92 : qPow((v + 0.055) / 1.055, 2.4);
}

qreal relLuminance(const QColor &c) {
    return 0.2126 * channelLum(c.red()) + 0.7152 * channelLum(c.green()) + 0.0722 * channelLum(c.blue());
}

qreal contrastRatio(const QColor &a, const QColor &b) {
    const qreal la = relLuminance(a), lb = relLuminance(b);
    return (qMax(la, lb) + 0.05) / (qMin(la, lb) + 0.05);
}

QColor parsedHex(const QMap<QString, QString> &map, const QString &key, const QColor &fallback) {
    const QColor c(map.value(key));
    return c.isValid() ? c : fallback;
}

QString toHex(const QColor &c) {
    return c.name(QColor::HexRgb).toLower();
}

QColor mixColor(const QColor &a, const QColor &b, qreal t) {
    return Style::mix(a, b, t);
}

class SwatchChip final : public QWidget {
public:
    explicit SwatchChip(const QColor &color, std::function<void()> onClick, QWidget *parent = nullptr)
        : QWidget(parent), m_color(color), m_click(std::move(onClick)) {
        setFixedSize(30, 30);
        setCursor(Qt::PointingHandCursor);
    }
    void setColor(const QColor &c) {
        m_color = c;
        update();
    }

protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const QRectF r = QRectF(rect()).adjusted(2, 2, -2, -2);
        p.setPen(QPen(Style::alpha(Style::get().ink(), 0.35), 1));
        p.setBrush(m_color.isValid() ? m_color : Style::get().paper());
        p.drawRoundedRect(r, 7, 7);
    }
    void mouseReleaseEvent(QMouseEvent *e) override {
        if (e->button() == Qt::LeftButton && rect().contains(e->pos()) && m_click)
            m_click();
    }

private:
    QColor m_color;
    std::function<void()> m_click;
};

} // namespace

// Live desktop preview: miniature wallpaper, Liquid glass island bar,
// terminal window showing all ANSI colors, and a sample UI card.
class ThemePreviewCanvas final : public QWidget {
public:
    explicit ThemePreviewCanvas(QWidget *parent = nullptr) : QWidget(parent) {
        setMinimumHeight(210);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        connect(&Thumbs::get(), &Thumbs::loaded, this, [this](const QString &path) {
            if (path == m_wallpaper)
                update();
        });
    }

    void setData(const QMap<QString, QString> &colors, const QString &wallpaper, bool light) {
        m_colors = colors;
        m_wallpaper = wallpaper;
        m_light = light;
        update();
    }

protected:
    void paintEvent(QPaintEvent *) override {
        const Style &st = Style::get();
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.setRenderHint(QPainter::SmoothPixmapTransform);

        const QRectF bounds = QRectF(rect()).adjusted(1, 1, -1, -1);
        QPainterPath clip;
        clip.addRoundedRect(bounds, 10, 10);
        p.setClipPath(clip);

        const QColor bg = parsedHex(m_colors, "background", m_light ? QColor("#f5f5f7") : QColor("#141720"));
        const QColor darkBg = parsedHex(m_colors, "dark_background", mixColor(bg, Qt::black, 0.25));
        const QColor lighterBg = parsedHex(m_colors, "lighter_background", mixColor(bg, Qt::white, 0.12));
        const QColor fg = parsedHex(m_colors, "foreground", m_light ? QColor("#181a20") : QColor("#e6e9ef"));
        const QColor accent = parsedHex(m_colors, "accent", QColor("#7aa2f7"));
        const QColor muted = parsedHex(m_colors, "muted", mixColor(bg, fg, 0.45));
        const QColor sel = parsedHex(m_colors, "selection", mixColor(bg, accent, 0.28));

        // Backdrop: chosen wallpaper or rich themed gradient
        const QImage wall = m_wallpaper.isEmpty() ? QImage() : Thumbs::get().image(m_wallpaper);
        if (!wall.isNull()) {
            const QSizeF cover = QSizeF(wall.size()).scaled(bounds.size(), Qt::KeepAspectRatioByExpanding);
            p.drawImage(QRectF(bounds.center().x() - cover.width() / 2, bounds.center().y() - cover.height() / 2,
                               cover.width(), cover.height()), wall);
        } else {
            QLinearGradient grad(bounds.topLeft(), bounds.bottomRight());
            grad.setColorAt(0.0, mixColor(bg, accent, 0.32));
            grad.setColorAt(0.55, bg);
            grad.setColorAt(1.0, mixColor(darkBg, parsedHex(m_colors, "magenta", accent), 0.28));
            p.fillRect(bounds, grad);
        }

        // Top Liquid Glass Island pill bar
        const QRectF bar(bounds.center().x() - 96, bounds.top() + 10, 192, 24);
        p.setPen(QPen(QColor(255, 255, 255, 165), 1.1));
        p.setBrush(Style::alpha(bg, 0.68));
        p.drawRoundedRect(bar, 12, 12);
        p.setPen(Qt::NoPen);
        p.setBrush(accent);
        p.drawRoundedRect(QRectF(bar.left() + 10, bar.top() + 5, 18, 14), 7, 7);
        p.setBrush(Style::alpha(fg, 0.28));
        p.drawEllipse(QPointF(bar.left() + 38, bar.center().y()), 3, 3);
        p.drawEllipse(QPointF(bar.left() + 49, bar.center().y()), 3, 3);
        p.setPen(fg);
        p.setFont(st.font(10, QFont::DemiBold));
        p.drawText(bar.adjusted(0, 0, -12, 0), Qt::AlignVCenter | Qt::AlignRight, QStringLiteral("14:32"));

        // Miniature Terminal window (left)
        const QRectF term(bounds.left() + 16, bounds.top() + 44, bounds.width() * 0.56 - 22, bounds.height() - 58);
        p.setPen(QPen(Style::alpha(accent, 0.65), 1.2));
        p.setBrush(Style::alpha(bg, 0.90));
        p.drawRoundedRect(term, 8, 8);
        p.setPen(Qt::NoPen);
        p.setBrush(Style::alpha(darkBg, 0.95));
        p.drawRoundedRect(QRectF(term.left(), term.top(), term.width(), 22), 8, 8);
        const QStringList ansiKeys = {"red", "orange", "yellow", "green", "cyan", "blue", "magenta", "brown"};
        for (int i = 0; i < 3; ++i) {
            p.setBrush(parsedHex(m_colors, ansiKeys[i], accent));
            p.drawEllipse(QPointF(term.left() + 14 + i * 12, term.top() + 11), 3.6, 3.6);
        }
        p.setFont(st.font(10, QFont::DemiBold));
        p.setPen(accent);
        p.drawText(QRectF(term.left() + 12, term.top() + 30, term.width() - 24, 16), Qt::AlignLeft, QStringLiteral("~/origami $ git status"));
        p.setPen(fg);
        p.drawText(QRectF(term.left() + 12, term.top() + 48, term.width() - 24, 16), Qt::AlignLeft, QStringLiteral("On branch main · clean"));
        p.setPen(muted);
        p.drawText(QRectF(term.left() + 12, term.top() + 66, term.width() - 24, 16), Qt::AlignLeft, QStringLiteral("# palette swatches"));

        // ANSI 16 color bar (8 normal + 6 bright)
        const QStringList brightKeys = {"bright_red", "bright_yellow", "bright_green", "bright_cyan", "bright_blue", "bright_magenta"};
        const qreal sw = qMin<qreal>(22, (term.width() - 28) / 8.0);
        for (int i = 0; i < ansiKeys.size(); ++i) {
            p.setBrush(parsedHex(m_colors, ansiKeys[i], accent));
            p.drawRoundedRect(QRectF(term.left() + 12 + i * (sw + 2), term.bottom() - 38, sw - 2, 12), 3, 3);
        }
        for (int i = 0; i < brightKeys.size(); ++i) {
            p.setBrush(parsedHex(m_colors, brightKeys[i], accent));
            p.drawRoundedRect(QRectF(term.left() + 12 + i * (sw + 2), term.bottom() - 22, sw - 2, 12), 3, 3);
        }

        // Miniature UI App Card (right)
        const QRectF card(term.right() + 12, term.top(), bounds.right() - term.right() - 28, term.height());
        p.setPen(QPen(Style::alpha(fg, 0.22), 1));
        p.setBrush(Style::alpha(lighterBg, 0.92));
        p.drawRoundedRect(card, 8, 8);
        p.setPen(fg);
        p.setFont(st.font(12, QFont::DemiBold));
        p.drawText(card.adjusted(12, 12, -12, -12), Qt::AlignTop | Qt::AlignLeft, QStringLiteral("Origami"));
        p.setPen(muted);
        p.setFont(st.font(10));
        p.drawText(card.adjusted(12, 32, -12, -12), Qt::AlignTop | Qt::AlignLeft | Qt::TextWordWrap, QStringLiteral("Selection & surface harmony"));
        // Selection bar
        p.setPen(Qt::NoPen);
        p.setBrush(sel);
        p.drawRoundedRect(QRectF(card.left() + 12, card.top() + 68, card.width() - 24, 22), 5, 5);
        p.setPen(parsedHex(m_colors, "selection_foreground", fg));
        p.setFont(st.font(10, QFont::DemiBold));
        p.drawText(QRectF(card.left() + 18, card.top() + 68, card.width() - 36, 22), Qt::AlignVCenter | Qt::AlignLeft, QStringLiteral("Selected item"));
        // Accent pill button
        const QRectF btn(card.left() + 12, card.bottom() - 36, card.width() - 24, 24);
        p.setBrush(accent);
        p.drawRoundedRect(btn, 6, 6);
        p.setPen(relLuminance(accent) > 0.45 ? QColor("#111318") : QColor("#ffffff"));
        p.drawText(btn, Qt::AlignCenter, QStringLiteral("Primary action"));

        p.setClipping(false);
        p.setPen(QPen(Style::alpha(st.ink(), 0.2), 1));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(bounds, 10, 10);
    }

private:
    QMap<QString, QString> m_colors;
    QString m_wallpaper;
    bool m_light = false;
};

ThemeStudio::ThemeStudio(OrigamiClient *client, QWidget *parent)
    : QWidget(parent), m_client(client) {
    auto *col = new QVBoxLayout(this);
    col->setContentsMargins(0, 0, 0, 0);
    col->setSpacing(14);

    // 1. Live Preview + WCAG Contrast Audit
    m_preview = new ThemePreviewCanvas(this);
    col->addWidget(m_preview);
    m_contrast = new Ink({}, 12, QFont::DemiBold, Ink::Soft, this);
    col->addWidget(m_contrast);

    // 2. Start from: existing theme, wallpaper extraction, or Base16 import
    auto *startCard = new Card(this);
    auto *startCol = new QVBoxLayout(startCard);
    startCol->setContentsMargins(16, 14, 16, 14);
    startCol->setSpacing(10);
    startCol->addWidget(new Ink(tr("Start from an existing theme, wallpaper, or Base16 scheme"), 13, QFont::DemiBold, Ink::Strong, startCard));

    auto *loadRow = new QHBoxLayout;
    loadRow->setSpacing(8);
    m_loadPicker = new PaperDropdown(startCard);
    m_loadPicker->setAccessibleName(tr("Load theme into Studio"));
    loadRow->addWidget(m_loadPicker, 1);

    auto *loadBtn = new PaperButton(tr("Load into Studio"), false, startCard);
    connect(loadBtn, &PaperButton::clicked, this, [this] {
        if (!m_loadPicker->current().isEmpty())
            loadTheme(m_loadPicker->current());
    });
    loadRow->addWidget(loadBtn);

    auto *newTheme = new PaperButton(tr("Create custom theme"), true, startCard);
    connect(newTheme, &PaperButton::clicked, this, &ThemeStudio::resetDraft);
    loadRow->addWidget(newTheme);

    auto *importB16 = new PaperButton(tr("Import Base16"), false, startCard);
    connect(importB16, &PaperButton::clicked, this, [this] {
        const QString file = QFileDialog::getOpenFileName(
            this, tr("Import Base16 scheme"), QDir::homePath(),
            tr("Base16 YAML (*.yaml *.yml);;All files (*)"));
        if (file.isEmpty())
            return;
        m_loading = true;
        syncActions();
        const auto revision = ++m_revision;
        m_client->convertBase16(file, [this, guard = QPointer(this), revision](const QString &id, const QString &err) {
            if (!guard || revision != m_revision)
                return;
            m_loading = false;
            syncActions();
            if (!err.isEmpty()) {
                emit said(err, true);
            } else {
                loadTheme(id);
            }
        });
    });
    loadRow->addWidget(importB16);
    startCol->addLayout(loadRow);

    // Matugen Wallpaper Palette Extractor
    auto *extractRow = new QHBoxLayout;
    extractRow->setSpacing(8);
    auto *pickImg = new PaperButton(tr("Extract from wallpaper"), false, startCard);
    connect(pickImg, &PaperButton::clicked, this, [this] {
        const QString startDir = QStandardPaths::writableLocation(QStandardPaths::PicturesLocation);
        const QString file = QFileDialog::getOpenFileName(
            this, tr("Choose wallpaper for palette"), startDir,
            tr("Pictures (*.jpg *.jpeg *.png *.webp)"));
        if (file.isEmpty())
            return;
        m_extractImage = file;
        if (!m_draft.backgrounds.contains(file))
            m_draft.backgrounds.prepend(file);
        updateWallpapersSummary();
        extractPalette();
    });
    extractRow->addWidget(pickImg);

    m_scheme = new ChipRow(startCard);
    m_scheme->setAccessibleName(tr("Extraction scheme"));
    m_scheme->setChips({{"tonal-spot", tr("Tonal")}, {"vibrant", tr("Vibrant")},
                        {"fidelity", tr("Fidelity")}, {"neutral", tr("Neutral")},
                        {"monochrome", tr("Mono")}});
    m_scheme->setCurrent("tonal-spot");
    connect(m_scheme, &ChipRow::picked, this, [this](const QString &) {
        if (!m_extractImage.isEmpty())
            extractPalette();
    });
    extractRow->addWidget(m_scheme, 1);

    m_seed = new ChipRow(startCard);
    m_seed->setAccessibleName(tr("Palette seed"));
    m_seed->setChips({{"0", "1"}, {"1", "2"}, {"2", "3"}, {"3", "4"}});
    m_seed->setCurrent("0");
    connect(m_seed, &ChipRow::picked, this, [this](const QString &) {
        if (!m_extractImage.isEmpty())
            extractPalette();
    });
    extractRow->addWidget(m_seed);
    startCol->addLayout(extractRow);
    col->addWidget(startCard);

    // 3. Name, Mode & Quick Harmonies
    auto *metaCard = new Card(this);
    auto *metaCol = new QVBoxLayout(metaCard);
    metaCol->setContentsMargins(16, 14, 16, 14);
    metaCol->setSpacing(10);

    auto *nameRow = new QHBoxLayout;
    nameRow->setSpacing(10);
    m_name = new QLineEdit(metaCard);
    m_name->setPlaceholderText(tr("My Custom Theme"));
    connect(m_name, &QLineEdit::textChanged, this, [this](const QString &t) {
        if (!m_updating)
            m_draft.name = t;
    });
    nameRow->addWidget(m_name, 1);

    m_mode = new ChipRow(metaCard);
    m_mode->setAccessibleName(tr("Theme mode"));
    m_mode->setChips({{"dark", tr("Dark")}, {"light", tr("Light")}});
    m_mode->setCurrent("dark");
    connect(m_mode, &ChipRow::picked, this, [this](const QString &m) {
        if (m_updating || m_draft.light == (m == "light"))
            return;
        m_draft.light = (m == "light");
        if (!m_extractImage.isEmpty())
            extractPalette();
        else {
            // Keep manual edits in each mode, including custom terminal colours.
            m_otherModeColors.swap(m_draft.colors);
            if (m_draft.colors.isEmpty()) {
                const bool light = m_draft.light;
                const QColor bg(light ? "#f5f6f8" : "#11141c");
                const QColor fg(light ? "#181b22" : "#e8ecf4");
                m_draft.colors["background"] = toHex(bg);
                m_draft.colors["foreground"] = toHex(fg);
                QColor accent = parsedHex(m_otherModeColors, "accent", QColor("#60a5fa"));
                m_draft.colors["accent"] = toHex(Theme::readableAccent(accent, bg));
                deriveMissingColors(true);
            }
            applyColorsToFields();
            updatePreview();
        }
    });
    nameRow->addWidget(m_mode);
    metaCol->addLayout(nameRow);

    auto *presetRow = new QHBoxLayout;
    presetRow->setSpacing(8);
    presetRow->addWidget(new Ink(tr("Quick starter"), 12, QFont::DemiBold, Ink::Soft, metaCard));
    m_presets = new ChipRow(metaCard);
    m_presets->setAccessibleName(tr("Theme starter presets"));
    m_presets->setChips({{"midnight", tr("Midnight")}, {"nordic", tr("Nordic")},
                         {"emerald", tr("Emerald")}, {"sunset", tr("Sunset")}, {"paper", tr("Paper Light")}});
    connect(m_presets, &ChipRow::picked, this, &ThemeStudio::applyPreset);
    presetRow->addWidget(m_presets, 1);

    auto *autoDerive = new PaperButton(tr("Auto-derive palette"), false, metaCard);
    connect(autoDerive, &PaperButton::clicked, this, [this] {
        deriveMissingColors(true);
        applyColorsToFields();
        updatePreview();
        emit said(tr("Derived surfaces and 16 terminal colours from your core roles."), false);
    });
    presetRow->addWidget(autoDerive);
    metaCol->addLayout(presetRow);
    col->addWidget(metaCard);

    // Helper to build a swatch + hex grid
    const auto addColorGrid = [this](QWidget *parentWidget, const QList<QPair<QString, QString>> &items, int columns) {
        auto *grid = new QGridLayout(parentWidget);
        grid->setContentsMargins(0, 0, 0, 0);
        grid->setHorizontalSpacing(12);
        grid->setVerticalSpacing(8);
        for (int i = 0; i < items.size(); ++i) {
            const QString &key = items[i].first;
            const QString &label = items[i].second;
            auto *cell = new QWidget(parentWidget);
            auto *row = new QHBoxLayout(cell);
            row->setContentsMargins(0, 0, 0, 0);
            row->setSpacing(6);
            auto *sw = new SwatchChip(QColor("#222630"), [this, key] { pickColor(key); }, cell);
            row->addWidget(sw);
            auto *v = new QVBoxLayout;
            v->setContentsMargins(0, 0, 0, 0);
            v->setSpacing(1);
            v->addWidget(new Ink(label, 11, QFont::DemiBold, Ink::Soft, cell));
            auto *edit = new QLineEdit(cell);
            edit->setMaxLength(7);
            edit->setMaximumWidth(86);
            edit->setPlaceholderText("#rrggbb");
            connect(edit, &QLineEdit::textEdited, this, [this, key, sw](const QString &text) {
                static const QRegularExpression re(QStringLiteral("^#[0-9a-fA-F]{6}$"));
                if (re.match(text).hasMatch()) {
                    m_draft.colors[key] = text.toLower();
                    sw->setColor(QColor(text));
                    updatePreview();
                }
            });
            v->addWidget(edit);
            row->addLayout(v);
            grid->addWidget(cell, i / columns, i % columns);
            m_fields.append({key, label, sw, edit});
        }
    };

    // 4. Core Roles Card
    auto *coreCard = new Card(this);
    auto *coreCol = new QVBoxLayout(coreCard);
    coreCol->setContentsMargins(16, 14, 16, 14);
    coreCol->setSpacing(10);
    coreCol->addWidget(new Ink(tr("Core colours"), 14, QFont::DemiBold, Ink::Strong, coreCard));
    auto *coreGrid = new QWidget(coreCard);
    addColorGrid(coreGrid, {
        {"background", tr("Background")},
        {"foreground", tr("Foreground")},
        {"accent", tr("Accent")},
        {"selection", tr("Selection")},
        {"muted", tr("Muted")},
    }, 3);
    coreCol->addWidget(coreGrid);

    // Collapsible Surface Ramp & 16-Color Terminal ANSI editors
    auto *toggleRow = new QHBoxLayout;
    toggleRow->setSpacing(8);
    auto *surfToggle = new PaperButton(tr("Surfaces & ink ramp"), false, coreCard);
    auto *ansiToggle = new PaperButton(tr("Terminal 16 ANSI colours"), false, coreCard);
    toggleRow->addWidget(surfToggle);
    toggleRow->addWidget(ansiToggle);
    toggleRow->addStretch();
    coreCol->addLayout(toggleRow);

    m_surfacesBox = new QWidget(coreCard);
    addColorGrid(m_surfacesBox, {
        {"darker_background", tr("Darker bg")},
        {"dark_background", tr("Dark bg")},
        {"lighter_background", tr("Lighter bg")},
        {"dark_foreground", tr("Soft ink")},
        {"light_foreground", tr("Light ink")},
        {"bright_foreground", tr("Bright ink")},
    }, 3);
    m_surfacesBox->setVisible(false);
    coreCol->addWidget(m_surfacesBox);

    m_ansiBox = new QWidget(coreCard);
    addColorGrid(m_ansiBox, {
        {"red", tr("Red")}, {"orange", tr("Orange")}, {"yellow", tr("Yellow")}, {"green", tr("Green")},
        {"cyan", tr("Cyan")}, {"blue", tr("Blue")}, {"magenta", tr("Magenta")}, {"brown", tr("Brown")},
        {"bright_red", tr("Bright red")}, {"bright_yellow", tr("Bright yellow")},
        {"bright_green", tr("Bright green")}, {"bright_cyan", tr("Bright cyan")},
        {"bright_blue", tr("Bright blue")}, {"bright_magenta", tr("Bright magenta")},
    }, 4);
    m_ansiBox->setVisible(false);
    coreCol->addWidget(m_ansiBox);

    connect(surfToggle, &PaperButton::clicked, this, [this] { m_surfacesBox->setVisible(!m_surfacesBox->isVisible()); });
    connect(ansiToggle, &PaperButton::clicked, this, [this] { m_ansiBox->setVisible(!m_ansiBox->isVisible()); });
    col->addWidget(coreCard);

    // 5. Theme Wallpapers Card
    auto *wallCard = new Card(this);
    auto *wallRow = new QHBoxLayout(wallCard);
    wallRow->setContentsMargins(16, 12, 16, 12);
    wallRow->setSpacing(10);
    m_wallInfo = new Ink(tr("No wallpapers attached yet."), 13, QFont::Normal, Ink::Soft, wallCard);
    wallRow->addWidget(m_wallInfo, 1);
    auto *addWalls = new PaperButton(tr("Add wallpapers"), false, wallCard);
    connect(addWalls, &PaperButton::clicked, this, [this] {
        const QString startDir = QStandardPaths::writableLocation(QStandardPaths::PicturesLocation);
        const QStringList files = QFileDialog::getOpenFileNames(
            this, tr("Add wallpapers to theme"), startDir,
            tr("Pictures (*.jpg *.jpeg *.png *.webp)"));
        for (const QString &f : files)
            if (!m_draft.backgrounds.contains(f))
                m_draft.backgrounds.append(f);
        updateWallpapersSummary();
        updatePreview();
    });
    wallRow->addWidget(addWalls);
    auto *clearWalls = new PaperButton(tr("Clear"), false, wallCard);
    connect(clearWalls, &PaperButton::clicked, this, [this] {
        m_extractImage.clear();
        m_draft.backgrounds.clear();
        updateWallpapersSummary();
        updatePreview();
    });
    wallRow->addWidget(clearWalls);
    col->addWidget(wallCard);

    // 6. Save / Apply / Fork / Delete Actions
    auto *actions = new QHBoxLayout;
    actions->setSpacing(10);
    m_saveApplyBtn = new PaperButton(tr("Save & apply theme"), true, this);
    connect(m_saveApplyBtn, &PaperButton::clicked, this, [this] { save(true); });
    actions->addWidget(m_saveApplyBtn);

    m_saveBtn = new PaperButton(tr("Save theme"), false, this);
    connect(m_saveBtn, &PaperButton::clicked, this, [this] { save(false); });
    actions->addWidget(m_saveBtn);

    m_forkBtn = new PaperButton(tr("Save as copy"), false, this);
    connect(m_forkBtn, &PaperButton::clicked, this, [this] {
        m_draft.id.clear();
        syncActions();
        if (!m_draft.name.endsWith(" Copy"))
            m_draft.name = (m_draft.name.isEmpty() ? tr("Custom Theme") : m_draft.name) + QStringLiteral(" Copy");
        m_name->setText(m_draft.name);
        save(false);
    });
    actions->addWidget(m_forkBtn);

    actions->addStretch();
    m_deleteBtn = new PaperButton(tr("Delete user theme"), false, this);
    m_deleteBtn->setVisible(false);
    connect(m_deleteBtn, &PaperButton::clicked, this, [this] {
        const QString id = m_draft.id;
        if (id.isEmpty() || id == m_client->themes().current || !m_client->applying().isEmpty())
            return;
        auto *confirm = new QMessageBox(QMessageBox::Warning, tr("Delete theme"),
                                        tr("Permanently delete %1 and its theme files?").arg(id),
                                        QMessageBox::Yes | QMessageBox::Cancel, this);
        confirm->setAttribute(Qt::WA_DeleteOnClose);
        confirm->setDefaultButton(QMessageBox::Cancel);
        connect(confirm, &QMessageBox::finished, this, [this, id, revision = m_revision](int result) {
            if (result != QMessageBox::Yes || revision != m_revision || id != m_draft.id || !m_deleteBtn->isEnabled())
                return;
            beginJob(Job::Delete);
            m_client->deleteUserTheme(id, [this, guard = QPointer(this), id, revision](bool ok, const QString &err) {
                if (!guard || revision != m_jobRevision || !finishJob(Job::Delete))
                    return;
                if (ok)
                    resetDraft();
                emit said(ok ? tr("Deleted user theme %1.").arg(id) : err, !ok);
            });
        });
        confirm->open();
    });
    actions->addWidget(m_deleteBtn);
    col->addLayout(actions);

    connect(m_client, &OrigamiClient::themesChanged, this, &ThemeStudio::rebuildThemePicker);
    connect(m_client, &OrigamiClient::themesChanged, this, &ThemeStudio::syncActions);
    connect(m_client, &OrigamiClient::statusChanged, this, [this] {
        if (m_client->status() == OrigamiClient::Status::Missing && (m_loading || m_job != Job::None)) {
            ++m_revision;
            m_loading = false;
            m_job = Job::None;
            syncActions();
            emit said(tr("Lost connection to origamid. Check installed themes before retrying."), true);
        }
    });
    connect(m_client, &OrigamiClient::customThemeSaved, this, [this](const QString &id, bool ok, const QString &err) {
        if (!finishJob(Job::Save))
            return;
        if (!ok) {
            emit said(err, true);
        } else {
            m_draft.id = id;
            m_draft.editable = true;
            syncActions();
            emit said(tr("Saved theme %1.").arg(id), false);
        }
    });
    connect(m_client, &OrigamiClient::paletteExtracted, this,
            [this](const QMap<QString, QString> &colors, bool ok, const QString &err) {
                if (!finishJob(Job::Extract))
                    return;
                if (!ok) {
                    emit said(err, true);
                    return;
                }
                m_draft.colors = colors;
                applyColorsToFields();
                updatePreview();
                emit said(tr("Extracted palette from wallpaper."), false);
            });

    rebuildThemePicker();
    resetDraft();
}

void ThemeStudio::resetDraft() {
    ++m_revision;
    m_loading = false;
    m_draft = {};
    m_presets->setCurrent("midnight");
    applyPreset("midnight");
    updateWallpapersSummary();
    syncActions();
}

void ThemeStudio::syncActions() {
    setEnabled(!m_loading && m_job == Job::None);
    m_deleteBtn->setVisible(m_draft.editable && !m_draft.id.isEmpty());
    m_deleteBtn->setEnabled(m_draft.id != m_client->themes().current && m_client->applying().isEmpty());
}

// Save and extraction signals carry no request ID. Keep one job in flight
// and ignore its result if a new draft was opened in the meantime.
void ThemeStudio::beginJob(Job job) {
    m_job = job;
    m_jobRevision = m_revision;
    syncActions();
}

bool ThemeStudio::finishJob(Job job) {
    if (m_job != job)
        return false;
    m_job = Job::None;
    syncActions();
    return m_jobRevision == m_revision;
}

void ThemeStudio::extractPalette() {
    beginJob(Job::Extract);
    m_client->extractPalette(m_extractImage, m_draft.light, m_scheme->current(), m_seed->current().toInt());
}

void ThemeStudio::rebuildThemePicker() {
    QList<PaperDropdown::Item> items;
    for (const auto &t : m_client->themes().list)
        items.append({t.id, t.name, t.light ? tr("Light") : tr("Dark")});
    m_loadPicker->setItems(items);
    if (!m_client->themes().current.isEmpty() && m_loadPicker->current().isEmpty())
        m_loadPicker->setCurrent(m_client->themes().current);
}

void ThemeStudio::loadTheme(const QString &id) {
    const auto revision = ++m_revision;
    m_loading = true;
    syncActions();
    m_client->readThemeDraft(id, [this, guard = QPointer(this), revision](const OrigamiClient::ThemeDraft &draft, const QString &err) {
        if (!guard || revision != m_revision)
            return;
        m_loading = false;
        syncActions();
        if (!err.isEmpty()) {
            emit said(err, true);
            return;
        }
        applyDraft(draft);
        emit said(tr("Loaded %1 into Theme Studio.").arg(draft.name), false);
    });
}

void ThemeStudio::applyDraft(const OrigamiClient::ThemeDraft &draft) {
    m_extractImage.clear();
    m_otherModeColors.clear();
    m_draft = draft;
    if (!draft.editable) {
        // Forking a built-in theme clears its ID so saving creates a clean user theme.
        m_draft.id.clear();
        m_draft.name = draft.name + QStringLiteral(" Custom");
    }
    m_updating = true;
    m_name->setText(m_draft.name);
    m_mode->setCurrent(m_draft.light ? "light" : "dark");
    m_updating = false;
    deriveMissingColors(false);
    applyColorsToFields();
    updateWallpapersSummary();
    m_loadPicker->setCurrent(draft.id);
    m_presets->setCurrent({});
    syncActions();
    updatePreview();
}

void ThemeStudio::applyPreset(const QString &preset) {
    m_draft.id.clear();
    m_draft.editable = true;
    m_deleteBtn->setVisible(false);
    m_extractImage.clear();
    m_otherModeColors.clear();
    m_draft.colors.clear();
    if (preset == "nordic") {
        m_draft.name = tr("Nordic Glass");
        m_draft.light = false;
        m_draft.colors["background"] = "#1c222d";
        m_draft.colors["foreground"] = "#eceff4";
        m_draft.colors["accent"] = "#88c0d0";
    } else if (preset == "emerald") {
        m_draft.name = tr("Emerald Forest");
        m_draft.light = false;
        m_draft.colors["background"] = "#0b1914";
        m_draft.colors["foreground"] = "#e3f2eb";
        m_draft.colors["accent"] = "#34d399";
    } else if (preset == "sunset") {
        m_draft.name = tr("Amber Dusk");
        m_draft.light = false;
        m_draft.colors["background"] = "#1b141a";
        m_draft.colors["foreground"] = "#f5e9e2";
        m_draft.colors["accent"] = "#f59e0b";
    } else if (preset == "paper") {
        m_draft.name = tr("Crisp Paper");
        m_draft.light = true;
        m_draft.colors["background"] = "#f5f6f8";
        m_draft.colors["foreground"] = "#181b22";
        m_draft.colors["accent"] = "#0071e3";
    } else {
        m_draft.name = tr("Midnight Obsidian");
        m_draft.light = false;
        m_draft.colors["background"] = "#11141c";
        m_draft.colors["foreground"] = "#e8ecf4";
        m_draft.colors["accent"] = "#60a5fa";
    }
    m_updating = true;
    m_name->setText(m_draft.name);
    m_mode->setCurrent(m_draft.light ? "light" : "dark");
    m_updating = false;
    deriveMissingColors(true);
    applyColorsToFields();
    updatePreview();
}

void ThemeStudio::deriveMissingColors(bool forceDerived) {
    const bool light = m_draft.light;
    const QColor bg = parsedHex(m_draft.colors, "background", light ? QColor("#f5f6f8") : QColor("#11141c"));
    const QColor fg = parsedHex(m_draft.colors, "foreground", light ? QColor("#181b22") : QColor("#e8ecf4"));
    const QColor accent = parsedHex(m_draft.colors, "accent", light ? QColor("#0071e3") : QColor("#60a5fa"));
    const auto setVal = [&](const QString &k, const QColor &c) {
        if (forceDerived || !QColor(m_draft.colors.value(k)).isValid())
            m_draft.colors[k] = toHex(c);
    };
    m_draft.colors["background"] = toHex(bg);
    m_draft.colors["foreground"] = toHex(fg);
    m_draft.colors["accent"] = toHex(accent);
    setVal("dark_background", mixColor(bg, light ? QColor("#d7dce6") : Qt::black, light ? 0.32 : 0.26));
    setVal("darker_background", mixColor(bg, light ? QColor("#c5cbd8") : Qt::black, light ? 0.45 : 0.48));
    setVal("lighter_background", mixColor(bg, fg, light ? 0.06 : 0.11));
    setVal("dark_foreground", mixColor(fg, bg, 0.25));
    setVal("light_foreground", mixColor(fg, light ? Qt::black : Qt::white, 0.14));
    setVal("bright_foreground", mixColor(fg, light ? Qt::black : Qt::white, 0.30));
    setVal("selection", mixColor(bg, accent, 0.28));
    setVal("selection_background", mixColor(bg, accent, 0.28));
    setVal("selection_foreground", fg);
    setVal("muted", mixColor(bg, fg, 0.48));

    const int ah = accent.hslHue() < 0 ? 215 : accent.hslHue();
    const auto harm = [&](int hue) -> QColor {
        int d = (ah - hue + 540) % 360 - 180;
        const int leaned = (hue + qBound(-14, d / 3, 14) + 360) % 360;
        return QColor::fromHsl(leaned, 165, light ? 105 : 176);
    };
    const QList<QPair<QString, int>> hues = {
        {"red", 4}, {"orange", 28}, {"yellow", 48}, {"green", 132}, {"cyan", 186}, {"blue", 216}, {"magenta", 292}
    };
    for (const auto &h : hues) {
        const QColor c = harm(h.second);
        setVal(h.first, c);
        if (h.first != "orange")
            setVal("bright_" + h.first, mixColor(c, light ? Qt::black : Qt::white, 0.20));
    }
    setVal("brown", mixColor(harm(28), bg, 0.32));
}

void ThemeStudio::applyColorsToFields() {
    m_updating = true;
    for (const ColorField &f : m_fields) {
        const QString val = m_draft.colors.value(f.key);
        if (f.hex)
            f.hex->setText(val);
        if (auto *sw = static_cast<SwatchChip *>(f.swatch))
            sw->setColor(QColor(val));
    }
    m_updating = false;
}

void ThemeStudio::pickColor(const QString &key) {
    const QColor initial(m_draft.colors.value(key, "#60a5fa"));
    const QColor picked = QColorDialog::getColor(initial, this, tr("Choose colour"));
    if (!picked.isValid())
        return;
    m_draft.colors[key] = toHex(picked);
    applyColorsToFields();
    updatePreview();
}

void ThemeStudio::updatePreview() {
    const QString cover = m_draft.backgrounds.isEmpty() ? QString() : m_draft.backgrounds.first();
    m_preview->setData(m_draft.colors, cover, m_draft.light);

    const QColor bg = parsedHex(m_draft.colors, "background", QColor("#11141c"));
    const QColor fg = parsedHex(m_draft.colors, "foreground", QColor("#e8ecf4"));
    const QColor accent = parsedHex(m_draft.colors, "accent", QColor("#60a5fa"));
    const qreal textRatio = contrastRatio(fg, bg);
    const qreal accentRatio = contrastRatio(accent, bg);
    const QString textGrade = textRatio >= 7.0 ? QStringLiteral("AAA")
                              : textRatio >= 4.5 ? QStringLiteral("AA")
                                                 : QStringLiteral("Low");
    const QString accentGrade = accentRatio >= 4.5 ? QStringLiteral("AA")
                                : accentRatio >= 3.0 ? QStringLiteral("OK")
                                                     : QStringLiteral("Low");
    m_contrast->setText(tr("Contrast audit · Text %1:1 (%2) · Accent %3:1 (%4)")
                            .arg(textRatio, 0, 'f', 1)
                            .arg(textGrade)
                            .arg(accentRatio, 0, 'f', 1)
                            .arg(accentGrade));
}

void ThemeStudio::updateWallpapersSummary() {
    if (m_draft.backgrounds.isEmpty())
        m_wallInfo->setText(tr("No wallpapers attached yet."));
    else
        m_wallInfo->setText(tr("%1 wallpaper(s) attached · Cover: %2")
                                .arg(m_draft.backgrounds.size())
                                .arg(QFileInfo(m_draft.backgrounds.first()).fileName()));
}

void ThemeStudio::save(bool apply) {
    m_draft.name = m_name->text().trimmed();
    if (m_draft.name.isEmpty()) {
        emit said(tr("Give your theme a name before saving."), true);
        return;
    }
    deriveMissingColors(false);
    beginJob(Job::Save);
    m_client->saveCustomTheme(m_draft, apply);
}
