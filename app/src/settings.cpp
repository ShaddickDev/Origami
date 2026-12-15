#include "settings.h"

#include <QRegularExpression>

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QStandardPaths>

// Steps of the same setting closer together than this are one gesture.
static const int kGestureMs = 900;

QString Settings::appSchemeName(const QString &scheme) {
    if (scheme == "matugen")
        return tr("Matugen");
    if (scheme == "light")
        return tr("Light");
    if (scheme == "dark")
        return tr("Dark");
    if (scheme == "custom")
        return tr("Custom");
    return tr("System");
}

QString Settings::lockStyleName(const QString &style) {
    if (style == "omarchy")
        return tr("The locker's own");
    if (style == "paper")
        return tr("Paper");
    if (style == "outline")
        return tr("Outline");
    if (style == "underline")
        return tr("Underline");
    return tr("Glass");
}

const QList<Settings::Spec> &Settings::specs() {
    static const QList<Spec> all = {
        {"bar.style", "strip", 0, 0, {"strip", "island", "floating"}},
        {"bar.position", "top", 0, 0, {"top", "bottom", "left", "right"}},
        {"bar.hideOmarchyBar", true, 0, 0, {}},
        {"bar.autohide", false, 0, 0, {}},
        {"bar.gap", 6, 0, 24, {}},
        {"bar.thickness", 36, 24, 80, {}},
        {"bar.width", 100, 15, 100, {}},
        {"bar.roundness", 100, 0, 100, {}},
        {"bar.islandOffset", 50, 0, 100, {}},
        {"bar.islandCurve", 16, 0, 36, {}},
        {"bar.islandRadius", 16, 0, 32, {}},
        {"bar.islandAction", "click", 0, 0, {"click", "hover", "hide"}},
        {"bar.clock24h", true, 0, 0, {}},
        {"bar.islandActivities", true, 0, 0, {}},
        {"bar.showTitle", true, 0, 0, {}},
        {"frames.mode", "tiling", 0, 0, {"tiling", "floating"}},
        {"frames.edgeSnap", true, 0, 0, {}},
        {"frames.floatingTitlebars", true, 0, 0, {}},
        {"frames.gapsIn", 5, 0, 40, {}},
        {"frames.gapsOut", 10, 0, 60, {}},
        {"frames.rounding", 0, 0, 30, {}},
        {"frames.border", 2, 0, 8, {}},
        {"glass.enabled", true, 0, 0, {}},
        {"glass.style", "frosted", 0, 0, {"frosted", "liquid", "clear"}},
        {"glass.blur", 14, 0, 40, {}},
        {"glass.refraction", 45, 0, 100, {}},
        {"glass.highlights", 60, 0, 100, {}},
        {"glass.dispersion", 15, 0, 100, {}},
        {"glass.depth", 12, 8, 32, {}},
        {"glass.tint", 28, 0, 100, {}},
        {"glass.adaptiveFrost", true, 0, 0, {}},
        {"glass.opacity", 86, 40, 100, {}},
        // Apps that stay solid: games and video by kind, others by class.
        {"glass.solidGames", true, 0, 0, {}},
        {"glass.solidVideo", true, 0, 0, {}},
        {"glass.solid", "", 0, 0, {}},
        {"interface.motion", "full", 0, 0, {"full", "reduced", "off"}},
        {"lock.style", "glass", 0, 0, {"omarchy", "glass", "paper", "outline", "underline"}},
        // App colours for GTK, Qt and Chromium-family browsers: the theme's,
        // Matugen Material You, light, dark or custom.
        {"apps.scheme", "system", 0, 0, {"system", "matugen", "light", "dark", "custom"}},
        {"apps.matugenSource", "wallpaper", 0, 0, {"wallpaper", "theme"}},
        {"apps.matugenType", "tonal-spot", 0, 0,
         {"tonal-spot", "vibrant", "fidelity", "expressive", "content", "neutral", "monochrome", "fruit-salad", "rainbow"}},
        {"apps.browser", true, 0, 0, {}},
        {"apps.background", "", 0, 0, {}},
        {"apps.foreground", "", 0, 0, {}},
        {"apps.accent", "", 0, 0, {}},
        // Moving wallpapers: when owe pauses them.
        {"motion.pauseCovered", true, 0, 0, {}},
        {"motion.battery", "poster", 0, 0, {"play", "pause", "poster"}},
        {"motion.pauseFor", "", 0, 0, {}},
        // A day theme and a night theme, and when each starts.
        {"themes.timeOfDay", false, 0, 0, {}},
        {"themes.hidden", "", 0, 0, {}},
        {"themes.day", "", 0, 0, {}},
        {"themes.night", "", 0, 0, {}},
        {"themes.dayStarts", "07:00", 0, 0, {}},
        {"themes.nightStarts", "19:00", 0, 0, {}},
        // Minutes between backgrounds; 0 is off.
        {"wallpapers.source", "theme", 0, 0, {"theme", "library", "favourites"}},
        {"wallpapers.slideshow", 0, 0, 1440, {}},
        // Advanced: finding moving wallpapers on MotionBGs and Pexels.
        {"motion.find", false, 0, 0, {}},
        // Advanced: finding pictures on Openverse and Pexels Photos.
        {"wallpapers.more", false, 0, 0, {}},
        // Advanced: palettes from Tinted Theming and Noctalia beside the catalog.
        {"themes.palettes", false, 0, 0, {}},
        {"interface.bursts", true, 0, 0, {}},
        // Spotlight: one symbol each, typed first to search just one kind.
        {"spotlight.prefix.commands", ">", 0, 0, {}},
        {"spotlight.prefix.files", "@", 0, 0, {}},
        {"spotlight.prefix.calc", "=", 0, 0, {}},
        {"spotlight.prefix.themes", "#", 0, 0, {}},
        {"spotlight.prefix.frames", "!", 0, 0, {}},
        // Where Spotlight opens: dropping out of an island bar, or centred.
        {"spotlight.place", "auto", 0, 0, {"auto", "centre"}},
        // Origami's own global shortcuts (empty = unbound).
        {"keys.spotlight", "SUPER + PERIOD", 0, 0, {}},
        {"keys.spotlightTap", "SUPER + Super_L", 0, 0, {}},
        {"keys.flyout", "SUPER + P", 0, 0, {}},
        {"keys.snap", "SUPER + Z", 0, 0, {}},
        {"keys.snapLeft", "SUPER + CTRL + ALT + LEFT", 0, 0, {}},
        {"keys.snapRight", "SUPER + CTRL + ALT + RIGHT", 0, 0, {}},
        {"keys.snapUp", "SUPER + CTRL + ALT + UP", 0, 0, {}},
        {"keys.snapDown", "SUPER + CTRL + ALT + DOWN", 0, 0, {}},
    };
    return all;
}

QString Settings::defaultPath() {
    return QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) + "/origami/settings.json";
}

Settings::Settings(const QString &path, QObject *parent) : QObject(parent), m_path(path.isEmpty() ? defaultPath() : path) {
    for (const Spec &s : specs())
        m_values.insert(s.key, s.fallback);
    load();
    m_save.setSingleShot(true);
    m_save.setInterval(180);
    connect(&m_save, &QTimer::timeout, this, &Settings::flush);
}

Settings::~Settings() {
    if (m_save.isActive())
        flush();
}

const Settings::Spec *Settings::spec(const QString &key) const {
    for (const Spec &s : specs())
        if (s.key == key)
            return &s;
    return nullptr;
}

QVariant Settings::normalise(const Spec &s, const QVariant &value, bool *ok) const {
    *ok = true;
    switch (s.fallback.typeId()) {
    case QMetaType::Bool:
        if (value.typeId() == QMetaType::Bool || value.canConvert<bool>())
            return value.toBool();
        break;
    case QMetaType::Int: {
        bool number = false;
        const double d = value.toDouble(&number);
        if (number)
            return qBound(s.min, int(qRound(d)), s.max);
        break;
    }
    default:
        if (s.choices.contains(value.toString()))
            return value.toString();
        // Window classes, space-separated: plain characters only, each once,
        // at most forty (origamid holds them to the same).
        if (s.key == "glass.solid" || s.key == "motion.pauseFor") {
            static const QRegularExpression plain(QStringLiteral("^[A-Za-z0-9._-]{1,80}$"));
            QStringList out;
            for (const QString &c : value.toString().split(QLatin1Char(' '), Qt::SkipEmptyParts)) {
                if (!plain.match(c).hasMatch()) {
                    *ok = false;
                    return s.fallback;
                }
                if (!out.contains(c) && out.size() < 40)
                    out << c;
            }
            return out.join(QLatin1Char(' '));
        }
        // A theme's folder name, or none.
        if (s.key == "themes.hidden") {
            static const QRegularExpression ids(QStringLiteral("^[A-Za-z0-9._ -]*$"));
            const QString list = value.toString().simplified();
            if (ids.match(list).hasMatch())
                return list;
            *ok = false;
            return s.fallback;
        }
        if (s.key == "themes.day" || s.key == "themes.night") {
            static const QRegularExpression id(QStringLiteral("^[A-Za-z0-9][A-Za-z0-9._-]{0,99}$"));
            const QString v = value.toString().trimmed();
            if (v.isEmpty() || (id.match(v).hasMatch() && !v.contains("..")))
                return v;
        }
        // A time of day, as hh:mm.
        if (s.key == "themes.dayStarts" || s.key == "themes.nightStarts") {
            static const QRegularExpression time(QStringLiteral("^([01][0-9]|2[0-3]):[0-5][0-9]$"));
            const QString v = value.toString().trimmed();
            if (time.match(v).hasMatch())
                return v;
        }
        // An app colour: the theme's own (empty), or #rrggbb.
        if (s.key.startsWith("apps.") && s.choices.isEmpty()) {
            static const QRegularExpression hex(QStringLiteral("^#[0-9a-fA-F]{6}$"));
            const QString v = value.toString().trimmed();
            if (v.isEmpty() || hex.match(v).hasMatch())
                return v.toLower();
        }
        // A prefix: one symbol, never a letter, digit or space, so it can't
        // swallow the start of an ordinary search.
        if (s.choices.isEmpty() && s.key.startsWith("spotlight.prefix.")) {
            const QString v = value.toString();
            if (v.size() == 1 && v[0].isPrint() && !v[0].isLetterOrNumber() && !v[0].isSpace())
                return v;
        }
        // Global shortcut combo ("SUPER + PERIOD") or empty (unbound).
        if (s.choices.isEmpty() && s.key.startsWith("keys.")) {
            static const QRegularExpression combo(QStringLiteral("^[A-Za-z0-9_+:\\s-]{0,80}$"));
            const QString v = value.toString().trimmed();
            if (v.isEmpty() || combo.match(v).hasMatch())
                return v;
        }
        break;
    }
    *ok = false;
    return s.fallback;
}

QVariant Settings::value(const QString &key) const { return m_values.value(key); }

bool Settings::set(const QString &key, const QVariant &value) {
    const Spec *s = spec(key);
    if (!s)
        return false;
    bool ok = false;
    const QVariant v = normalise(*s, value, &ok);
    if (!ok)
        return false;
    const QVariant before = m_values.value(key);
    if (before == v)
        return true;
    // Two kinds of search can't share a prefix.
    if (key.startsWith("spotlight.prefix."))
        for (const Spec &other : specs())
            if (other.key != key && other.key.startsWith("spotlight.prefix.") && m_values.value(other.key) == v)
                return false;
    // One gesture, one undo step.
    if (!m_undo.isEmpty() && m_undo.last().key == key && m_lastStep.isValid() && m_lastStep.elapsed() < kGestureMs)
        m_undo.last().after = v;
    else
        m_undo.append({key, before, v});
    m_lastStep.restart();
    m_redo.clear();
    apply(key, v);
    return true;
}

void Settings::apply(const QString &key, const QVariant &value) {
    m_values.insert(key, value);
    m_save.start();
    emit changed(key);
}

QString Settings::undo() {
    if (m_undo.isEmpty())
        return {};
    const Step step = m_undo.takeLast();
    m_redo.append(step);
    m_lastStep.invalidate();
    apply(step.key, step.before);
    return step.key;
}

QString Settings::redo() {
    if (m_redo.isEmpty())
        return {};
    const Step step = m_redo.takeLast();
    m_undo.append(step);
    m_lastStep.invalidate();
    apply(step.key, step.after);
    return step.key;
}

QString Settings::describe(const QString &key) const {
    const QVariant v = value(key);
    const auto onOff = [&](const QString &on, const QString &off) { return v.toBool() ? on : off; };
    if (key == "bar.style")
        return tr("Bar style: %1").arg(v.toString() == "island"     ? tr("Island")
                                       : v.toString() == "floating" ? tr("Floating")
                                                                    : tr("Strip"));
    if (key == "bar.position")
        return v.toString() == "bottom" ? tr("Bar moved to the bottom")
               : v.toString() == "left"  ? tr("Bar moved to the left")
               : v.toString() == "right" ? tr("Bar moved to the right")
                                         : tr("Bar moved to the top");
    if (key == "bar.hideOmarchyBar")
        return onOff(tr("Omarchy's bar hides behind Origami's"), tr("Omarchy's bar stays visible"));
    if (key == "bar.autohide")
        return onOff(tr("The bar hides until you reach for it"), tr("The bar stays put"));
    if (key == "bar.width")
        return tr("Bar length: %1%").arg(v.toInt());
    if (key == "bar.thickness")
        return tr("Bar size: %1 px").arg(v.toInt());
    if (key == "bar.gap")
        return tr("Edge gap: %1 px").arg(v.toInt());
    if (key == "bar.roundness")
        return tr("Bar roundness: %1%").arg(v.toInt());
    if (key == "bar.islandOffset")
        return tr("Island position: %1%").arg(v.toInt());
    if (key == "bar.islandCurve")
        return tr("Island curve: %1 px").arg(v.toInt());
    if (key == "bar.islandRadius")
        return tr("Island corners: %1 px").arg(v.toInt());
    if (key == "bar.islandAction") {
        const QString act = v.toString();
        if (act == "hover")
            return tr("Island action: Show on hover");
        if (act == "hide")
            return tr("Island action: Hide");
        return tr("Island action: Show on click");
    }
    if (key == "frames.mode")
        return v.toString() == "floating" ? tr("Window mode: Floating first") : tr("Window mode: Tiling");
    if (key == "frames.edgeSnap")
        return onOff(tr("Magnetic edge snapping on"), tr("Magnetic edge snapping off"));
    if (key == "frames.floatingTitlebars")
        return onOff(tr("Floating titlebars and smooth snap on"), tr("Floating titlebars and smooth snap off"));
    if (key == "frames.gapsIn")
        return tr("Gaps between frames: %1 px").arg(v.toInt());
    if (key == "frames.gapsOut")
        return tr("Gaps at the screen edge: %1 px").arg(v.toInt());
    if (key == "frames.rounding")
        return tr("Frame corners: %1 px").arg(v.toInt());
    if (key == "frames.border")
        return tr("Frame borders: %1 px").arg(v.toInt());
    if (key == "glass.enabled")
        return onOff(tr("Glass on"), tr("Glass off"));
    if (key == "glass.style")
        return tr("Glass: %1").arg(v.toString() == "liquid" ? tr("Liquid") : v.toString() == "clear" ? tr("Clear")
                                                                                                     : tr("Frosted"));
    if (key == "glass.refraction") return tr("Refraction: %1%").arg(v.toInt());
    if (key == "glass.highlights") return tr("Highlights: %1%").arg(v.toInt());
    if (key == "glass.dispersion") return tr("Dispersion: %1%").arg(v.toInt());
    if (key == "glass.depth") return tr("Rim depth: %1 px").arg(v.toInt());
    if (key == "glass.tint") return tr("Glass tint: %1%").arg(v.toInt());
    if (key == "glass.adaptiveFrost")
        return onOff(tr("Adaptive frost on"), tr("Adaptive frost off"));
    if (key == "glass.blur")
        return tr("Blur: %1").arg(v.toInt());
    if (key == "motion.pauseCovered")
        return onOff(tr("Moving wallpapers pause under windows"), tr("Moving wallpapers play under windows"));
    if (key == "themes.hidden")
        return tr("Hidden Omarchy themes");
    if (key == "themes.timeOfDay")
        return onOff(tr("Day and night themes on"), tr("Day and night themes off"));
    if (key == "themes.day" || key == "themes.night")
        return v.toString().isEmpty() ? (key == "themes.day" ? tr("No day theme") : tr("No night theme"))
                                      : (key == "themes.day" ? tr("Day theme: %1") : tr("Night theme: %1")).arg(v.toString());
    if (key == "themes.dayStarts")
        return tr("Day starts at %1").arg(v.toString());
    if (key == "themes.nightStarts")
        return tr("Night starts at %1").arg(v.toString());
    if (key == "wallpapers.source")
        return tr("Slideshow source changed");
    if (key == "wallpapers.slideshow")
        return v.toInt() == 0 ? tr("Slideshow off") : tr("A new background every %n minutes", "", v.toInt());
    if (key == "motion.find")
        return onOff(tr("Finding moving wallpapers on"), tr("Finding moving wallpapers off"));
    if (key == "themes.palettes")
        return onOff(tr("Palettes beside the catalog on"), tr("Palettes beside the catalog off"));
    if (key == "wallpapers.more")
        return onOff(tr("More places for pictures on"), tr("More places for pictures off"));
    if (key == "motion.battery")
        return v.toString() == "play" ? tr("On battery: keep playing") : v.toString() == "pause" ? tr("On battery: hold the frame")
                                                                                              : tr("On battery: a still picture");
    if (key == "lock.style")
        return tr("Lock screen: %1").arg(lockStyleName(v.toString()));
    if (key == "apps.scheme")
        return tr("App colours: %1").arg(appSchemeName(v.toString()));
    if (key == "apps.matugenSource")
        return tr("Matugen source: %1").arg(v.toString() == "theme" ? tr("Theme accent") : tr("Wallpaper"));
    if (key == "apps.matugenType")
        return tr("Matugen palette: %1").arg(v.toString());
    if (key == "apps.browser")
        return onOff(tr("Theme browsers with app colours on"), tr("Theme browsers with app colours off"));
    if (key == "apps.background" || key == "apps.foreground" || key == "apps.accent") {
        const QString what = key == "apps.background" ? tr("App background") : key == "apps.foreground" ? tr("App text")
                                                                                                         : tr("App accent");
        return v.toString().isEmpty() ? tr("%1: the theme's").arg(what) : tr("%1: %2").arg(what, v.toString());
    }
    if (key == "glass.opacity")
        return tr("Opacity: %1%").arg(v.toInt());
    if (key == "glass.solidGames")
        return onOff(tr("Games stay solid"), tr("Games get glass"));
    if (key == "glass.solidVideo")
        return onOff(tr("Video stays solid"), tr("Video gets glass"));
    if (key == "glass.solid")
        return tr("Apps that stay solid: %1").arg(v.toString().isEmpty() ? tr("none") : v.toString());
    if (key == "interface.motion")
        return tr("Motion: %1").arg(v.toString() == "off" ? tr("Off") : v.toString() == "reduced" ? tr("Reduced")
                                                                                                    : tr("Full"));
    if (key == "interface.bursts")
        return onOff(tr("Paper bursts on"), tr("Paper bursts off"));
    if (key == "motion.pauseFor")
        return v.toString().isEmpty() ? tr("Moving wallpapers pause for no extra apps")
                                      : tr("Moving wallpapers pause for %1").arg(v.toString());
    if (key == "spotlight.prefix.commands")
        return tr("Omarchy commands now start with %1").arg(v.toString());
    if (key == "spotlight.prefix.files")
        return tr("Files now start with %1").arg(v.toString());
    if (key == "spotlight.prefix.calc")
        return tr("Sums now start with %1").arg(v.toString());
    if (key == "spotlight.prefix.themes")
        return tr("Themes now start with %1").arg(v.toString());
    if (key == "spotlight.prefix.frames")
        return tr("Frames now start with %1").arg(v.toString());
    if (key.startsWith("keys."))
        return v.toString().isEmpty() ? tr("Shortcut cleared") : tr("Shortcut set to %1").arg(v.toString());
    if (key == "spotlight.place")
        return v.toString() == "centre" ? tr("Spotlight opens in the middle of the screen")
                                        : tr("Spotlight drops out of an island bar");
    return key;
}

void Settings::load() {
    QFile file(m_path);
    if (!file.exists())
        return;
    if (!file.open(QIODevice::ReadOnly)) {
        setProblem(tr("Couldn't read %1: %2").arg(m_path, file.errorString()));
        return;
    }
    QJsonParseError error;
    const QJsonDocument doc = QJsonDocument::fromJson(file.readAll(), &error);
    if (!doc.isObject()) {
        setProblem(tr("%1 isn't valid, so the defaults are in use: %2").arg(m_path, error.errorString()));
        return;
    }
    const QJsonObject obj = doc.object();
    for (const Spec &s : specs()) {
        if (!obj.contains(s.key))
            continue;
        bool ok = false;
        const QVariant v = normalise(s, obj.value(s.key).toVariant(), &ok);
        if (ok)
            m_values.insert(s.key, v);
    }
}

bool Settings::flush() {
    m_save.stop();
    QJsonObject obj;
    for (const Spec &s : specs())
        obj.insert(s.key, QJsonValue::fromVariant(m_values.value(s.key)));
    QDir().mkpath(QFileInfo(m_path).absolutePath());
    QSaveFile file(m_path);
    file.setDirectWriteFallback(false);
    if (!file.open(QIODevice::WriteOnly) || file.write(QJsonDocument(obj).toJson()) < 0 || !file.commit()) {
        setProblem(tr("Couldn't save %1: %2").arg(m_path, file.errorString()));
        return false;
    }
    setProblem({});
    emit saved();
    return true;
}

void Settings::follow() {
    if (m_watcher)
        return;
    m_watcher = new QFileSystemWatcher(this);
    // The app saves by renaming a new file into place, which ends a watch on
    // the file itself, so the folder is watched too, and both re-armed.
    const auto arm = [this] {
        const QString dir = QFileInfo(m_path).absolutePath();
        QDir().mkpath(dir);
        if (!m_watcher->directories().contains(dir))
            m_watcher->addPath(dir);
        if (QFile::exists(m_path) && !m_watcher->files().contains(m_path))
            m_watcher->addPath(m_path);
    };
    arm();
    m_reread.setSingleShot(true);
    m_reread.setInterval(60);
    connect(&m_reread, &QTimer::timeout, this, [this, arm] {
        arm();
        reread();
    });
    connect(m_watcher, &QFileSystemWatcher::fileChanged, &m_reread, qOverload<>(&QTimer::start));
    connect(m_watcher, &QFileSystemWatcher::directoryChanged, &m_reread, qOverload<>(&QTimer::start));
}

void Settings::reload() {
    m_save.stop();
    reread();
}

void Settings::reread() {
    QFile file(m_path);
    if (!file.exists()) {
        const QHash<QString, QVariant> before = m_values;
        for (const Spec &s : specs())
            m_values.insert(s.key, s.fallback);
        setProblem({});
        for (const Spec &s : specs())
            if (before.value(s.key) != m_values.value(s.key))
                emit changed(s.key);
        return;
    }
    if (!file.open(QIODevice::ReadOnly))
        return; // Transient rename race: keep current values instead of wiping to defaults.
    QJsonParseError error;
    const QJsonDocument doc = QJsonDocument::fromJson(file.readAll(), &error);
    if (!doc.isObject())
        return; // Partial write/rename race: keep current values intact.
    const QJsonObject obj = doc.object();
    const QHash<QString, QVariant> before = m_values;
    for (const Spec &s : specs()) {
        if (!obj.contains(s.key)) {
            m_values.insert(s.key, s.fallback);
            continue;
        }
        bool ok = false;
        const QVariant v = normalise(s, obj.value(s.key).toVariant(), &ok);
        m_values.insert(s.key, ok ? v : s.fallback);
    }
    setProblem({});
    for (const Spec &s : specs())
        if (before.value(s.key) != m_values.value(s.key))
            emit changed(s.key);
}

void Settings::setProblem(const QString &problem) {
    if (problem == m_problem)
        return;
    m_problem = problem;
    emit problemChanged();
}
