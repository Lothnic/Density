#pragma once
// The grade being edited, as 1.0 main.Desk holds it: settings (integer ticks), keyframes, undo
// history and the stock registry, with the panel actions of panel.py, filmlab.py, curves.py, hsl.py,
// keyframes.py and main.Desk (adjust, choice, preset, reset, entry, undo). Exposed to QML as `grade`.
#include <QObject>
#include <QVariant>
#include <mutex>
#include "keyframes.h"
#include "lut.h"
#include "project.h"

// filmlab.parse: typed display text -> tick clamped to the range; nullopt when it is not a number.
std::optional<int> parseEntry(const std::string& key, const std::string& text);
// panel.refresh: the numeric field's text for a tick.
std::string displayValue(const std::string& key, int tick);

// stocks.profiles: the app's one stock registry. An import appends to it (stocks.register), so a
// "Stock" index names the same film in every model until restart, when user profiles sort by key.
std::vector<Stock>& appStocks();

class GradeModel : public QObject {
    Q_OBJECT
    Q_PROPERTY(int revision READ revision NOTIFY changed)
    Q_PROPERTY(bool canUndo READ canUndo NOTIFY changed)
    Q_PROPERTY(bool canRedo READ canRedo NOTIFY changed)
    Q_PROPERTY(double time READ time WRITE setTime NOTIFY changed)  // playhead, seconds
    Q_PROPERTY(bool video READ video WRITE setVideo NOTIFY changed) // keyframes need a clip
    Q_PROPERTY(bool raw READ raw WRITE setRaw NOTIFY changed)       // the source is a RAW photo
    Q_PROPERTY(QVariantList presets READ presets NOTIFY changed)
    Q_PROPERTY(QString presetName READ presetName NOTIFY changed)
    Q_PROPERTY(QVariantMap map READ map NOTIFY changed)  // the settings as {key: tick}, for the recipe browser

public:
    explicit GradeModel(QObject* parent = nullptr);

    Settings settings() const { return p_; }  // ticks as 1.0 stores them
    Settings graded() const;                   // with profile.* filled in; safe from any thread
    Settings gradedAt(double t) const;         // graded() with keyframes evaluated at media time t; any thread
    const Keyframes& keyframes() const { return kf_; }
    const std::vector<Stock>& stocks() const { return stocks_; }
    void load(const Settings& p, const Keyframes& kf = {});  // a new edit: clears history
    void apply(const Settings& p);                           // replace the settings as one undo step

    int revision() const { return revision_; }
    bool canUndo() const { return history_.canUndo(); }
    bool canRedo() const { return history_.canRedo(); }
    double time() const { return time_; }
    void setTime(double t);
    bool video() const { return video_; }
    void setVideo(bool v);
    bool raw() const { return raw_; }
    void setRaw(bool v);
    QVariantList presets() const;
    QString presetName() const;
    QVariantMap map() const;
    // A grade from QML (a recipe applied in the browser): its controls replace the settings as one undo step.
    Q_INVOKABLE void applyMap(const QVariantMap& m);

    // Control spec (core/controls.inc): {name, label, min, max, initial, scale, unit, decimals, choices}.
    Q_INVOKABLE QVariantMap control(const QString& k) const;
    // Controls of a 1.0 panel in controls.inc order; module "*" = any.
    Q_INVOKABLE QStringList names(const QString& panel, const QString& module = "*") const;
    Q_INVOKABLE int value(const QString& k) const { return p_.integer(k.toStdString()); }
    Q_INVOKABLE int menuIndex(const QString& k) const;
    Q_INVOKABLE QString display(const QString& k) const;
    Q_INVOKABLE bool shown(const QString& k) const;    // control or "group:<name>"
    Q_INVOKABLE bool enabled(const QString& k) const;  // control or "module:<name>"
    Q_INVOKABLE QString info(const QString& which) const;

    Q_INVOKABLE void remember();
    Q_INVOKABLE void adjust(const QString& k, int v, bool dragging = false);  // main.Desk.adjust
    Q_INVOKABLE void choice(const QString& k, int v);                         // main.Desk.choice
    bool goldStock() const;    // the film in use is Harvest 200, the one with a crystal model
    void toEveryCrystal();     // physical Harvest 200, every crystal, some grain: one undo step
    Q_INVOKABLE void entry(const QString& k, const QString& text);            // filmlab.entry
    Q_INVOKABLE void reset(const QString& module);                            // filmlab.reset
    Q_INVOKABLE bool edited(const QString& module) const;                     // any control off its default
    Q_INVOKABLE void preset(const QString& name);                             // main.Desk.preset
    // The settings that choosing film `index` (a Stock value, 0 = no film) gives, without choosing it:
    // the Films panel previews these. film() applies them as one undo step.
    Settings withFilm(int index) const;
    void film(int index);
    Q_INVOKABLE void isolate();                                               // main.Desk.isolate
    Q_INVOKABLE void agePad(int years, int damage, bool record);              // panel.AgePad
    Q_INVOKABLE void undo();
    Q_INVOKABLE void redo();

    // curves.py: 256 output levels (0-1) of a channel's own curve; points 0-2 at 64, 128, 192.
    Q_INVOKABLE QVariantList curve(int channel) const;
    Q_INVOKABLE int curveLevel(int channel, int point) const;
    // CurvePad.set_level; false (and no undo step) when the level is unchanged.
    Q_INVOKABLE bool setCurve(int channel, int point, int level, bool record);
    Q_INVOKABLE void curveReset(int channel);
    Q_INVOKABLE QString curveDetail(int channel, int point) const;
    Q_INVOKABLE void hslReset(int band);  // hsl.build reset

    // keyframes.py: 0 none, 1 the control has keys elsewhere, 2 a key at the playhead.
    Q_INVOKABLE int keyState(const QString& k) const;
    Q_INVOKABLE QString keyEasing(const QString& k) const;
    Q_INVOKABLE void keyToggle(const QString& k);
    Q_INVOKABLE void keyEase(const QString& k);

    // main.Desk.add_profile with profile_dialog values. Returns the error text, "" on success.
    Q_INVOKABLE QString addProfile(const QString& path, const QString& name, int iso, const QString& kind,
                                   double grain, const QString& source);
    // profile_dialog prefill: {name, kind, iso, grain, source} from the file name or a .lstock.
    Q_INVOKABLE QVariantMap profileFields(const QString& path) const;

signals:
    void changed();
    void message(const QString& text);  // status line or warning (1.0 status / warn)
    void notice(const QString& text);   // what undo, redo or a reset just did, shown briefly on the canvas

private:
    void toGold();  // Harvest 200 with its usual texture, unless it is in use
    void set(const std::string& k, double v) { p_ = p_.with(k, v); }
    void sync();  // main.Desk.sync: re-key keyed controls, publish
    double now() const { return video_ ? time_ : 0; }
    const Stock* stock() const;
    Settings picked(int index) const;  // main.Desk.preset for a stock
    QString difference(const Settings& from, const Settings& to) const;  // "Contrast: 20 → 0"
    int stockIndex(const std::string& key) const;

    Settings p_;
    Keyframes kf_;
    History history_;
    std::vector<Stock>& stocks_;  // appStocks()
    double time_ = 0;
    bool video_ = false, raw_ = false;
    int revision_ = 0;
    mutable std::mutex lock_;
    Settings graded_;
    Keyframes keysShared_;  // kf_ as of the last sync, for gradedAt (under lock_)
};
