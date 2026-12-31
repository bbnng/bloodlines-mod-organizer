#include "vtmbfiles.h"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSaveFile>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#include <algorithm>

namespace vtmb
{

namespace
{
  bool same(const QString& a, const QString& b)
  {
    return a.compare(b, Qt::CaseInsensitive) == 0;
  }

  QByteArray readAll(const QString& file, qint64 max = 4 * 1024 * 1024)
  {
    QFile f(file);
    return f.open(QIODevice::ReadOnly) ? f.read(max) : QByteArray();
  }

  QString text(QByteArray bytes)
  {
    if (bytes.startsWith("\xEF\xBB\xBF")) {
      bytes.remove(0, 3);
    }
    // names in old files can be in the system's code page
    auto utf8 = QStringDecoder(QStringDecoder::Utf8);
    QString s = utf8(bytes);
    return utf8.hasError() ? QString::fromLocal8Bit(bytes) : s;
  }

  QString skipPrefix(const QString& s)
  {
    int i = 0;
    while (i < s.size() && !s[i].isDigit()) {
      ++i;
    }
    return s.mid(i);
  }
}  // namespace

bool isAssetFolder(const QString& name)
{
  static const std::set<QString> names = {
      "cfg",       "cl_dlls", "dlg",      "dlls",      "expressions", "fonts",
      "maps",      "media",   "materials", "models",   "particles",   "python",
      "resource",  "scripts", "shaders",  "sound",     "vdata"};
  return names.contains(name.toLower());
}

// ---------------------------------------------------------------------------- versions

bool validVersion(const QString& s)
{
  static const QRegularExpression re("^[^0-9.]{0,8}[0-9]+(\\.[0-9]+)*$");
  return s.size() <= 40 && re.match(s).hasMatch();
}

int compareVersions(const QString& a, const QString& b)
{
  const QStringList x = skipPrefix(a).split('.'), y = skipPrefix(b).split('.');
  for (qsizetype i = 0; i < std::max(x.size(), y.size()); ++i) {
    const auto part = [&](const QStringList& l) {
      static const QRegularExpression digits("^[0-9]*");
      return i < l.size() ? digits.match(l[i]).captured().toULongLong() : 0ull;
    };
    if (part(x) != part(y)) {
      return part(x) < part(y) ? -1 : 1;
    }
  }
  return 0;
}

// ---------------------------------------------------------------------------- mod.ini

ModManifest parseManifest(const QByteArray& bytes)
{
  ModManifest m;
  m.present = true;

  QString section, requires_;
  QMap<QString, QString> values;
  for (const QString& raw : text(bytes).split('\n')) {
    const QString line = raw.trimmed();
    if (line.isEmpty() || line[0] == ';' || line[0] == '#') {
      continue;
    }
    if (line[0] == '[') {
      section = line.mid(1, line.indexOf(']') - 1).trimmed().toLower();
      continue;
    }
    const auto eq = line.indexOf('=');
    if (section != "mod" || eq < 1) {
      continue;
    }
    const QString key = line.left(eq).trimmed().toLower();
    if (!values.contains(key)) {  // BLSE takes the first one
      values[key] = line.mid(eq + 1).trimmed();
    }
  }

  m.name         = values["name"];
  m.version      = values["version"];
  m.author       = values["author"];
  m.description  = values["description"];
  m.requiresBlse = values["requires_blse"];

  if (!m.version.isEmpty() && !validVersion(m.version)) {
    m.error = QString("version '%1' is not a version (1.0, 2.3.1)").arg(m.version);
  } else if (!m.requiresBlse.isEmpty() && !validVersion(m.requiresBlse)) {
    m.error = QString("requires_blse '%1' is not a version").arg(m.requiresBlse);
  }

  static const QRegularExpression separators("[,;]");
  for (const QString& part : values["requires"].split(separators)) {
    const QString item = part.trimmed();
    if (item.isEmpty()) {
      continue;
    }
    const auto ge = item.indexOf(">=");
    Requirement r{item.left(ge).trimmed(), ge < 0 ? QString() : item.mid(ge + 2).trimmed()};
    if (r.folder.isEmpty() || (ge >= 0 && !validVersion(r.minVersion))) {
      m.error = QString("requires '%1' cannot be read").arg(item);
      continue;
    }
    m.requirements.push_back(r);
  }
  return m;
}

ModManifest readManifest(const QString& blseModFolder)
{
  const QString file = blseModFolder + "/mod.ini";
  return QFileInfo(file).isFile() ? parseManifest(readAll(file, 1 << 16)) : ModManifest();
}

// ---------------------------------------------------------------------------- loadorder.txt

LoadOrder LoadOrder::parse(const QByteArray& bytes)
{
  LoadOrder o;
  QString all = text(bytes);
  all.replace("\r\n", "\n");
  if (all.endsWith('\n')) {
    all.chop(1);
  }
  if (all.isEmpty()) {
    return o;
  }

  std::set<QString> seen;
  for (const QString& raw : all.split('\n')) {
    Line line;
    const auto hash = raw.indexOf('#');
    QString name    = (hash < 0 ? raw : raw.left(hash)).trimmed();
    if (name.startsWith('-')) {
      line.enabled = false;
      name         = name.mid(1).trimmed();
    }
    if (name.isEmpty() || !seen.insert(name.toLower()).second) {
      line.text = raw;
    } else {
      line.folder = name;
      if (hash >= 0) {
        // keep the space in front of the comment
        qsizetype from = hash;
        while (from > 0 && raw[from - 1].isSpace()) {
          --from;
        }
        line.comment = raw.mid(from);
      }
    }
    o.m_lines.push_back(line);
  }
  return o;
}

LoadOrder LoadOrder::read(const QString& file)
{
  return parse(readAll(file));
}

std::vector<OrderEntry> LoadOrder::entries() const
{
  std::vector<OrderEntry> v;
  for (const Line& l : m_lines) {
    if (!l.folder.isEmpty()) {
      v.push_back({l.folder, l.enabled});
    }
  }
  return v;
}

bool LoadOrder::contains(const QString& folder) const
{
  return std::any_of(m_lines.begin(), m_lines.end(), [&](const Line& l) {
    return !l.folder.isEmpty() && same(l.folder, folder);
  });
}

void LoadOrder::apply(const std::vector<OrderEntry>& managed)
{
  std::set<QString> names;
  for (const auto& e : managed) {
    names.insert(e.folder.toLower());
  }

  // a comment behind a name belongs to the mod and moves with it
  QMap<QString, QString> comments;
  std::vector<Line*> slots_;
  for (Line& l : m_lines) {
    if (!l.folder.isEmpty() && names.contains(l.folder.toLower())) {
      comments[l.folder.toLower()] = l.comment;
      slots_.push_back(&l);
    }
  }

  if (m_lines.empty() && !managed.empty()) {
    // the same words as BLSE writes into a new file
    m_lines.push_back({{}, true, "# BLSE mod folders (Bin/loader/blse/mods), in load order: "
                                 "a later line wins over an earlier one.", {}});
    m_lines.push_back({{}, true, "# Put a '-' before a name to switch that mod off.", {}});
  }

  const std::size_t have = slots_.size();
  for (std::size_t i = 0; i < have; ++i) {
    *slots_[i] = {managed[i].folder, managed[i].enabled, {},
                  comments.value(managed[i].folder.toLower())};
  }
  for (std::size_t i = have; i < managed.size(); ++i) {
    m_lines.push_back({managed[i].folder, managed[i].enabled, {},
                       comments.value(managed[i].folder.toLower())});
  }
}

void LoadOrder::remove(const QString& folder)
{
  std::erase_if(m_lines, [&](const Line& l) {
    return !l.folder.isEmpty() && same(l.folder, folder);
  });
}

QByteArray LoadOrder::toBytes() const
{
  QString s;
  for (const Line& l : m_lines) {
    if (l.folder.isEmpty()) {
      s += l.text;
    } else {
      s += (l.enabled ? "" : "-") + l.folder + l.comment;
    }
    s += "\r\n";
  }
  return s.toUtf8();
}

bool LoadOrder::write(const QString& file, QString* error) const
{
  QDir().mkpath(QFileInfo(file).absolutePath());
  QSaveFile f(file);
  if (f.open(QIODevice::WriteOnly)) {
    f.write(toBytes());
    if (f.commit()) {
      return true;
    }
  }
  if (error) {
    *error = f.errorString();
  }
  return false;
}

// ---------------------------------------------------------------------------- mod list <-> order

std::vector<OrderEntry> orderFromMods(const std::vector<ModFolders>& mods,
                                      const std::set<QString>& foldersOff)
{
  // who decides about a folder that several mods hold
  QMap<QString, std::size_t> owner;
  for (std::size_t i = 0; i < mods.size(); ++i) {
    for (const QString& f : mods[i].folders) {
      const auto it = owner.find(f.toLower());
      if (it == owner.end() || mods[i].active || !mods[*it].active) {
        owner[f.toLower()] = i;
      }
    }
  }

  std::vector<OrderEntry> out;
  for (std::size_t i = 0; i < mods.size(); ++i) {
    for (const QString& f : mods[i].folders) {
      if (owner[f.toLower()] == i) {
        out.push_back({f, mods[i].active && !foldersOff.contains(f.toLower())});
      }
    }
  }
  return out;
}

ModListChange modsFromOrder(const std::vector<ModFolders>& mods,
                            const std::set<QString>& foldersOff, const LoadOrder& order)
{
  ModListChange c;
  c.foldersOff = foldersOff;

  QMap<QString, int> place;
  QMap<QString, bool> on;
  int n = 0;
  for (const auto& e : order.entries()) {
    place[e.folder.toLower()] = n++;
    on[e.folder.toLower()]    = e.enabled;
  }

  const auto now = orderFromMods(mods, foldersOff);
  QMap<QString, bool> onNow;
  for (const auto& e : now) {
    onNow[e.folder.toLower()] = e.enabled;
  }

  // A mod stands where its last folder stands: that one decides over the most other mods.
  // Folders without a line load after all others, as in BLSE.
  struct Placed
  {
    QString mod;
    int place;
  };
  std::vector<Placed> placed;
  for (const auto& m : mods) {
    if (m.folders.isEmpty()) {
      continue;
    }
    int at = -1;
    for (const QString& f : m.folders) {
      at = std::max(at, place.value(f.toLower(), n));
    }
    placed.push_back({m.mod, at});

    bool any = false, changed = false;
    for (const QString& f : m.folders) {
      const QString key = f.toLower();
      const bool want   = on.value(key, onNow.value(key));
      any |= want;
      changed |= want != onNow.value(key);
    }
    if (!changed) {
      continue;
    }

    if (!any && m.onlyBlse) {
      // nothing of it is left: untick the whole mod
      if (m.active) {
        c.active[m.mod] = false;
      }
      for (const QString& f : m.folders) {
        c.foldersOff.erase(f.toLower());
      }
      continue;
    }
    if (any && !m.active) {
      c.active[m.mod] = true;
    }
    if (any || m.active) {
      // the mod stays, single folders are off
      for (const QString& f : m.folders) {
        const QString key = f.toLower();
        if (on.value(key, onNow.value(key))) {
          c.foldersOff.erase(key);
        } else {
          c.foldersOff.insert(key);
        }
      }
    }
  }

  std::vector<Placed> sorted = placed;
  std::stable_sort(sorted.begin(), sorted.end(), [](const auto& a, const auto& b) {
    return a.place < b.place;
  });
  for (std::size_t i = 0; i < sorted.size(); ++i) {
    c.order.push_back(sorted[i].mod);
    c.reorders |= sorted[i].mod != placed[i].mod;
  }
  return c;
}

// ---------------------------------------------------------------------------- requirements

std::vector<Issue> checkRequirements(const std::vector<InstalledFolder>& loading,
                                     const QString& blse)
{
  const std::size_t n = loading.size();
  std::vector<QString> refused(n);
  const auto find = [&](const QString& name) -> std::optional<std::size_t> {
    for (std::size_t i = 0; i < n; ++i) {
      if (same(loading[i].folder, name)) {
        return i;
      }
    }
    return {};
  };

  for (std::size_t i = 0; i < n; ++i) {
    const auto& m = loading[i].manifest;
    if (!m.error.isEmpty()) {
      refused[i] = "its mod.ini has a mistake: " + m.error;
    } else if (!blse.isEmpty() && !m.requiresBlse.isEmpty() &&
               compareVersions(blse, m.requiresBlse) < 0) {
      refused[i] =
          QString("needs BLSE %1 or newer (yours is %2)").arg(m.requiresBlse, blse);
    }
  }

  // a mod that is off can switch off the mods that need it
  for (bool changed = true; changed;) {
    changed = false;
    for (std::size_t i = 0; i < n; ++i) {
      if (!refused[i].isEmpty()) {
        continue;
      }
      for (const auto& r : loading[i].manifest.requirements) {
        const auto j = find(r.folder);
        QString why;
        if (!j) {
          why = QString("needs the mod \"%1\", which is not installed or switched off")
                    .arg(r.folder);
        } else if (!refused[*j].isEmpty()) {
          why = QString("needs the mod \"%1\", which cannot load").arg(r.folder);
        } else if (!r.minVersion.isEmpty()) {
          const QString have = loading[*j].manifest.version;
          if (compareVersions(have, r.minVersion) < 0) {
            why = QString("needs \"%1\" %2 or newer (%3)")
                      .arg(r.folder, r.minVersion,
                           have.isEmpty() ? QString("yours has no version")
                                          : "yours is " + have);
          }
        }
        if (!why.isEmpty()) {
          refused[i] = why;
          changed    = true;
          break;
        }
      }
    }
  }

  std::vector<Issue> issues;
  for (std::size_t i = 0; i < n; ++i) {
    if (!refused[i].isEmpty()) {
      issues.push_back({loading[i].folder, refused[i], true, {}});
      continue;
    }
    for (const auto& r : loading[i].manifest.requirements) {
      const auto j = find(r.folder);
      if (j && *j > i) {
        issues.push_back({loading[i].folder,
                          QString("should load after \"%1\", which it needs").arg(r.folder),
                          false, loading[*j].folder});
      }
    }
  }
  return issues;
}

QString blseVersion(const QString& blseVtm)
{
  // BLSE keeps its version as a text of its own ("0.8.4", older ones "b0.5.48")
  const QByteArray data = readAll(blseVtm, 64 * 1024 * 1024);
  if (!data.contains("BLSE %s starting")) {
    return {};
  }
  static const QRegularExpression re(
      QString("(?<![0-9A-Za-z.])b?[0-9]{1,3}\\.[0-9]{1,4}\\.[0-9]{1,4}(?=%1)")
          .arg("\\x{0}"));
  QString best;
  for (auto it = re.globalMatch(QString::fromLatin1(data)); it.hasNext();) {
    const QString s = it.next().captured();
    if (best.isEmpty() || compareVersions(s, best) > 0) {
      best = s;
    }
  }
  return best;
}

// ---------------------------------------------------------------------------- game files

GameFile gameFile(const QString& pathInGameFolder, const QStringList& conversions)
{
  QString p = pathInGameFolder.toLower();
  p.replace('\\', '/');
  while (p.startsWith('/')) {
    p.remove(0, 1);
  }

  static const QString blse = BlseModsDir.toLower() + '/';
  if (p.startsWith(blse)) {
    const auto slash = p.indexOf('/', blse.size());
    if (slash < 0) {
      return {};
    }
    const QString in = p.mid(slash + 1);
    if (in.startsWith("blse/plugins/") && in.endsWith(".dll")) {
      // of two plugins with the same file name only one is loaded
      return {"plugin:" + in.mid(13), 2};
    }
    if (in.startsWith("blse/") || in.startsWith("save/") || in == "cfg/config.cfg" ||
        !in.contains('/')) {
      return {};  // read by BLSE itself, or never given to the game
    }
    return {in, 2};
  }
  const auto below = [&](const QString& dir, int layer) -> GameFile {
    const QString in = p.mid(dir.size());
    if (!in.contains('/') || in.startsWith("save/") || in == "cfg/config.cfg") {
      return {};
    }
    return {in, layer};
  };
  if (p.startsWith("unofficial_patch/")) {
    return below("unofficial_patch/", 1);
  }
  for (const QString& c : conversions) {
    const QString prefix = c.toLower() + '/';
    if (p.startsWith(prefix)) {
      return below(prefix, 1);
    }
  }
  if (p.startsWith("vampire/")) {
    return below("vampire/", 0);
  }
  return {};
}

// ---------------------------------------------------------------------------- downloads

const Node* Node::dir(const QString& n) const
{
  for (const Node& d : dirs) {
    if (same(d.name, n)) {
      return &d;
    }
  }
  return nullptr;
}

bool Node::hasFile(const QString& n) const
{
  return files.contains(n, Qt::CaseInsensitive);
}

QString withGameFolder(const QString& arguments, const QString& folder)
{
  static const QRegularExpression chosen("(^|[\\s\"])-(game|launcher)(?=[\\s\"]|$)",
                                         QRegularExpression::CaseInsensitiveOption);
  if (folder.isEmpty() || chosen.match(arguments).hasMatch()) {
    return arguments;
  }
  return ("-game " + folder + " " + arguments).trimmed();
}

QString chosenGameFolder(const QString& arguments)
{
  static const QRegularExpression re("(?:^|\\s)-game\\s+(?:\"([^\"]*)\"|(\\S+))",
                                     QRegularExpression::CaseInsensitiveOption);
  const auto m = re.match(arguments);
  return m.captured(1).isEmpty() ? m.captured(2) : m.captured(1);
}

QString gameTitle(const QByteArray& gameinfo)
{
  static const QRegularExpression re("^\\s*\"?game\"?\\s+\"([^\"\\r\\n]*)\"",
                                     QRegularExpression::CaseInsensitiveOption |
                                         QRegularExpression::MultilineOption);
  // it also becomes the name of a shortcut
  static const QRegularExpression unfit("[\\x00-\\x1f\\x7f/\\\\:*?<>|]+");
  return re.match(text(gameinfo)).captured(1).remove(unfit).simplified().left(60).trimmed();
}

bool staysInside(const QString& path)
{
  const QString p = QString(path).replace('\\', '/');
  if (p.contains(':') || p.contains(QChar(0)) || p.startsWith('/')) {
    return false;
  }
  for (QString part : p.split('/')) {
    // Windows drops dots and spaces at the end of a name: ".. " is ".." too
    const bool up = part.startsWith("..");
    while (part.endsWith('.') || part.endsWith(' ')) {
      part.chop(1);
    }
    if (up && part.isEmpty()) {
      return false;
    }
  }
  return true;
}

bool isDocumentation(const QString& fileName)
{
  static const QRegularExpression names(
      "readme|licen[sc]e|notice|changelog|changes|credits|copying|manual|^install\\.txt$",
      QRegularExpression::CaseInsensitiveOption);
  static const QStringList types = {"md",  "pdf", "url", "html", "htm", "rtf", "doc",
                                    "docx", "png", "jpg", "jpeg", "gif", "bmp"};
  return names.match(fileName).hasMatch() ||
         types.contains(QFileInfo(fileName).suffix().toLower());
}

namespace
{
  bool isBlseMod(const Node& n)
  {
    return n.hasFile("mod.ini") || n.dir("blse");
  }

  bool hasAssets(const Node& n)
  {
    return std::any_of(n.dirs.begin(), n.dirs.end(), [](const Node& d) {
      return isAssetFolder(d.name);
    });
  }

  // a total conversion: a new folder beside Vampire, started with -game <folder>
  bool isGameContent(const Node& n)
  {
    return n.hasFile("gameinfo.txt") || n.dir("cl_dlls") ||
           (n.dir("dlls") && n.dir("vdata"));
  }

  bool isTranslation(const QString& f)
  {
    static const QRegularExpression re(
        "^[a-z0-9][a-z0-9_-]*_(english|german|french|spanish|italian|russian|polish|"
        "portuguese|brazilian|chinese|japanese|korean|czech|turkish|dutch|swedish|"
        "ukrainian|hungarian)\\.txt$",
        QRegularExpression::CaseInsensitiveOption);
    return re.match(f).hasMatch() && !isDocumentation(f);
  }

  Layout recognizeAt(const Node& n, const QStringList& path, int depth,
                     const QStringList& conversions)
  {
    Layout l;
    l.root = path;

    if (n.dir("Bin") || n.dir("Unofficial_Patch") || n.dir("Vampire") ||
        std::any_of(conversions.begin(), conversions.end(), [&](const QString& c) {
          return n.dir(c) != nullptr;
        })) {
      l.shape = Shape::GameFolder;
      return l;
    }
    if (n.hasFile("gameinfo.txt")) {
      l.shape = Shape::Conversion;
      return l;
    }
    const bool vtm = std::any_of(n.files.begin(), n.files.end(), [](const QString& f) {
      return f.endsWith(".vtm", Qt::CaseInsensitive);
    });
    if (vtm) {
      l.shape = Shape::LoaderFiles;
      return l;
    }
    if (isBlseMod(n)) {
      l.shape = Shape::BlseContent;
      return l;
    }
    if (hasAssets(n)) {
      l.shape = Shape::Assets;
      return l;
    }

    // every folder is a mod of its own (a download can hold several)
    QStringList mods;
    bool conversion = false;
    for (const Node& d : n.dirs) {
      if (isBlseMod(d)) {
        mods.push_back(d.name);
      } else if (isGameContent(d)) {
        conversion = true;
      }
    }
    if (!mods.isEmpty() && mods.size() == static_cast<qsizetype>(n.dirs.size())) {
      l.shape       = Shape::BlseFolders;
      l.blseFolders = mods;
      return l;
    }
    if (conversion) {
      l.shape = Shape::GameFolder;
      return l;
    }

    // only wrapped in a folder
    QStringList rest;
    for (const QString& f : n.files) {
      if (!isDocumentation(f)) {
        rest.push_back(f);
      }
    }
    if (n.dirs.size() == 1 && depth < 4) {
      const Node& d = n.dirs.front();
      Layout in     = recognizeAt(d, path + QStringList{d.name}, depth + 1, conversions);
      if (in.shape != Shape::Unknown) {
        return in;
      }
    }
    if (!n.dirs.empty() || rest.isEmpty()) {
      return l;
    }
    const auto all = [&](auto&& f) {
      return std::all_of(rest.begin(), rest.end(), f);
    };
    const auto any = [&](const char* suffix) {
      return std::any_of(rest.begin(), rest.end(), [&](const QString& f) {
        return f.endsWith(suffix, Qt::CaseInsensitive);
      });
    };
    if (all(isTranslation)) {
      l.shape = Shape::Translation;
    } else if (any(".dll")) {
      l.shape = Shape::Plugins;
    } else if (any(".py")) {
      l.shape = Shape::Scripts;
    }
    return l;
  }
}  // namespace

Layout recognize(const Node& download, const QStringList& conversions)
{
  return recognizeAt(download, {}, 0, conversions);
}

QString folderNameFrom(const QString& modName)
{
  static const QRegularExpression other("[^A-Za-z0-9_-]+"), ends("^_+|_+$");
  QString s = modName.trimmed().toLower();
  s.replace(other, "_");
  s.remove(ends);
  return s.isEmpty() ? QString("mod") : s;
}

// ---------------------------------------------------------------------------- settings

namespace
{
  struct IniLine
  {
    QString key;    // "section\nname" in lower case, empty for other lines
    QString value;  // as written, with a trailing comment
    QString before; // up to and including "=" and the spaces behind it
    QString raw;
  };

  std::vector<IniLine> iniLines(const QByteArray& bytes)
  {
    std::vector<IniLine> v;
    QString section;
    QString all = text(bytes);
    all.replace("\r\n", "\n");
    for (const QString& raw : all.split('\n')) {
      const QString t = raw.trimmed();
      IniLine l;
      l.raw = raw;
      if (t.startsWith('[')) {
        section = t.mid(1, t.indexOf(']') - 1).trimmed().toLower();
      } else if (!t.isEmpty() && t[0] != ';' && t[0] != '#' && t.indexOf('=') > 0) {
        auto eq       = raw.indexOf('=');
        l.key         = section + '\n' + raw.left(eq).trimmed().toLower();
        qsizetype val = eq + 1;
        while (val < raw.size() && raw[val].isSpace()) {
          ++val;
        }
        l.before = raw.left(val);
        l.value  = raw.mid(val).trimmed();
      }
      v.push_back(l);
    }
    return v;
  }
}  // namespace

QByteArray mergeSettings(const QByteArray& fresh, const QByteArray& installed,
                         const QByteArray& edited)
{
  if (edited.isEmpty() || (!installed.isEmpty() && installed == edited)) {
    return fresh;
  }
  if (fresh.isEmpty()) {
    return edited;
  }

  QMap<QString, QString> was, now;
  for (const auto& l : iniLines(installed)) {
    if (!l.key.isEmpty() && !was.contains(l.key)) {
      was[l.key] = l.value;
    }
  }
  for (const auto& l : iniLines(edited)) {
    if (!l.key.isEmpty() && !now.contains(l.key)) {
      now[l.key] = l.value;
    }
  }

  QStringList out;
  for (const auto& l : iniLines(fresh)) {
    const bool changed = !l.key.isEmpty() && now.contains(l.key) &&
                         (!was.contains(l.key) || was[l.key] != now[l.key]);
    out.push_back(changed ? l.before + now[l.key] : l.raw);
  }
  QString s = out.join(fresh.contains("\r\n") ? "\r\n" : "\n");
  return (fresh.startsWith("\xEF\xBB\xBF") ? QByteArray("\xEF\xBB\xBF") : QByteArray()) +
         s.toUtf8();
}

bool isSettingsFile(const QString& pathInGameFolder)
{
  QString p = QDir::fromNativeSeparators(pathInGameFolder).toLower();
  static const QRegularExpression loader("^bin/loader/[^/]+\\.ini$"),
      blse("^bin/loader/blse/blse\\.ini$"), mod("^bin/loader/blse/mods/([^/]+)/\\1\\.ini$");
  return loader.match(p).hasMatch() || blse.match(p).hasMatch() || mod.match(p).hasMatch();
}

// ---------------------------------------------------------------------------- folder redirects

FolderRedirects FolderRedirects::parse(const QByteArray& bytes)
{
  FolderRedirects r;
  QString all = text(bytes);
  all.replace("\r\n", "\n");
  for (const QString& raw : all.split('\n')) {
    const auto eq = raw.lastIndexOf('=');
    if (eq < 1) {
      continue;
    }
    const QString mod   = raw.left(eq).trimmed();
    const QString value = raw.mid(eq + 1).trimmed();
    if (mod.isEmpty() || value.isEmpty()) {
      continue;
    }
    const QStringList parts = value.split('|', Qt::SkipEmptyParts);
    if (parts.isEmpty()) {
      continue;
    }
    const QString folder = parts.front().trimmed();
    QStringList sources;
    for (qsizetype i = 1; i < parts.size(); ++i) {
      const QString s = parts[i].trimmed();
      if (!s.isEmpty() && !sources.contains(s, Qt::CaseInsensitive)) {
        sources.push_back(s);
      }
    }
    if (!folder.isEmpty()) {
      r.set(mod, folder, sources);
    }
  }
  return r;
}

FolderRedirects FolderRedirects::read(const QString& file)
{
  return parse(readAll(file));
}

QString FolderRedirects::target(const QString& mod) const
{
  return entry(mod).target;
}

QStringList FolderRedirects::sources(const QString& mod) const
{
  return entry(mod).sources;
}

FolderRedirect FolderRedirects::entry(const QString& mod) const
{
  for (auto it = m_entries.constBegin(); it != m_entries.constEnd(); ++it) {
    if (same(it.key(), mod)) {
      return it.value();
    }
  }
  return {};
}

void FolderRedirects::set(const QString& mod, const QString& folder,
                          const QStringList& sources)
{
  removeMod(mod);
  const QString clean = folder.trimmed();
  if (!mod.isEmpty() && !clean.isEmpty()) {
    QStringList cleanSources;
    for (const QString& s : sources) {
      const QString t = s.trimmed();
      if (!t.isEmpty() && !cleanSources.contains(t, Qt::CaseInsensitive)) {
        cleanSources.push_back(t);
      }
    }
    m_entries[mod] = {clean, cleanSources};
  }
}

bool FolderRedirects::renameMod(const QString& oldName, const QString& newName)
{
  for (auto it = m_entries.begin(); it != m_entries.end(); ++it) {
    if (same(it.key(), oldName)) {
      const FolderRedirect redir = it.value();
      m_entries.erase(it);
      if (!newName.isEmpty()) {
        set(newName, redir.target, redir.sources);
      }
      return true;
    }
  }
  return false;
}

bool FolderRedirects::removeMod(const QString& mod)
{
  for (auto it = m_entries.begin(); it != m_entries.end(); ++it) {
    if (same(it.key(), mod)) {
      m_entries.erase(it);
      return true;
    }
  }
  return false;
}

QMap<QString, QString> FolderRedirects::all() const
{
  QMap<QString, QString> out;
  for (auto it = m_entries.constBegin(); it != m_entries.constEnd(); ++it) {
    out[it.key()] = it.value().target;
  }
  return out;
}

QByteArray FolderRedirects::toBytes() const
{
  QString s;
  for (auto it = m_entries.constBegin(); it != m_entries.constEnd(); ++it) {
    s += it.key() + "=" + it.value().target;
    for (const QString& src : it.value().sources) {
      s += "|" + src;
    }
    s += "\r\n";
  }
  return s.toUtf8();
}

bool FolderRedirects::write(const QString& file, QString* error) const
{
  if (m_entries.isEmpty()) {
    if (QFileInfo::exists(file) && !QFile::remove(file)) {
      if (error) {
        *error = QString("could not remove %1").arg(file);
      }
      return false;
    }
    return true;
  }
  QDir().mkpath(QFileInfo(file).absolutePath());
  QSaveFile f(file);
  if (f.open(QIODevice::WriteOnly)) {
    f.write(toBytes());
    if (f.commit()) {
      return true;
    }
  }
  if (error) {
    *error = f.errorString();
  }
  return false;
}

QStringList contentFolders(const QStringList& topDirs,
                           const QStringList& conversionFolders)
{
  QString vampire, patch;
  QStringList others;
  for (const QString& d : topDirs) {
    if (same(d, "Vampire")) {
      if (vampire.isEmpty()) {
        vampire = d;
      }
    } else if (same(d, "Unofficial_Patch")) {
      if (patch.isEmpty()) {
        patch = d;
      }
    } else if (conversionFolders.contains(d, Qt::CaseInsensitive) &&
               !others.contains(d, Qt::CaseInsensitive)) {
      others.push_back(d);
    }
  }
  std::sort(others.begin(), others.end(), [](const QString& a, const QString& b) {
    return a.compare(b, Qt::CaseInsensitive) < 0;
  });
  QStringList out;
  if (!vampire.isEmpty()) {
    out.push_back(vampire);
  }
  if (!patch.isEmpty()) {
    out.push_back(patch);
  }
  out.append(others);
  return out;
}

bool isGameFolderProvider(const QString& modPath)
{
  if (modPath.isEmpty()) {
    return false;
  }
  const QDir dir(modPath);
  const bool hasExe = QFileInfo::exists(dir.filePath("Vampire.exe"));
  for (const QString& d : dir.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name)) {
    if (QFileInfo::exists(dir.filePath(d + "/gameinfo.txt"))) {
      return true;
    }
    if (hasExe && same(d, "Unofficial_Patch")) {
      return true;
    }
  }
  return false;
}

bool canRedirectMod(const QString& modPath, const QStringList& conversionFolders,
                    QStringList* outContentFolders)
{
  if (modPath.isEmpty() || isGameFolderProvider(modPath)) {
    if (outContentFolders) {
      outContentFolders->clear();
    }
    return false;
  }
  const QStringList topDirs =
      QDir(modPath).entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
  const QStringList folders = contentFolders(topDirs, conversionFolders);
  if (outContentFolders) {
    *outContentFolders = folders;
  }
  return !folders.isEmpty();
}

ModRedirectPlan planModRedirect(const QString& modPath, const QString& chosenTarget,
                                const QStringList& conversionFolders,
                                bool targetAvailable,
                                const QStringList& chosenSources)
{
  ModRedirectPlan plan;
  const QString target = chosenTarget.trimmed();
  if (target.isEmpty()) {
    return plan;
  }
  QStringList folders;
  if (!canRedirectMod(modPath, conversionFolders, &folders)) {
    return plan;
  }

  QStringList selected;
  if (chosenSources.isEmpty()) {
    selected = folders;
  } else {
    for (const QString& f : folders) {
      if (chosenSources.contains(f, Qt::CaseInsensitive)) {
        selected.push_back(f);
      }
    }
    if (selected.isEmpty()) {
      selected = folders;
    }
  }

  // If the mod already has a folder matching the target, give it highest precedence (last)
  for (qsizetype i = 0; i + 1 < selected.size(); ++i) {
    if (same(selected[i], target)) {
      const QString match = selected.takeAt(i);
      selected.push_back(match);
      break;
    }
  }

  plan.redirected        = true;
  plan.targetAvailable   = targetAvailable;
  plan.targetFolder      = target;
  plan.allContentFolders = folders;
  plan.contentFolders    = selected;
  return plan;
}

// ---------------------------------------------------------------------------- .exe staging

ExeDownload parseExeDownload(const QString& exeFileName)
{
  ExeDownload d;
  d.name = QFileInfo(exeFileName).completeBaseName();
  // name, mod number, version, date, a random part
  static const QRegularExpression nexus(
      "^(.+) ([1-9][0-9]*) (\\S+) [0-9]{4}-[0-9]{2}-[0-9]{2}T[0-9]{2}-[0-9]{2}Z \\S+$");
  if (const auto m = nexus.match(d.name); m.hasMatch()) {
    d.name  = m.captured(1);
    d.modId = m.captured(2).toInt();
  }
  return d;
}

QString suggestModNameFromExe(const QString& exeFileName)
{
  QString name = parseExeDownload(exeFileName).name;
  // the patch's installers: "VTMBup121.rc1" is 12.1
  static const QRegularExpression patch("^VTMBup([0-9]{1,2})([0-9])(?![0-9])",
                                        QRegularExpression::CaseInsensitiveOption);
  if (const auto m = patch.match(name); m.hasMatch()) {
    return QString("Unofficial Patch %1.%2").arg(m.captured(1), m.captured(2));
  }
  name.replace('_', ' ');
  name = name.simplified();
  static const QRegularExpression trailing(
      "(?:[\\s-]+(?:setup|installer|install))+$",
      QRegularExpression::CaseInsensitiveOption);
  const QString stripped = QString(name).remove(trailing).trimmed();
  if (!stripped.isEmpty()) {
    name = stripped;
  }
  static const QRegularExpression bad("[\\\\/:*?\"<>|]+");
  name.remove(bad);
  name = name.simplified();
  return name.isEmpty() ? QStringLiteral("Installed Mod") : name;
}

QString detectExeInstallerArgs(const QString& exePath, const QString& stagingNativeDir)
{
  if (exePath.isEmpty() || stagingNativeDir.isEmpty()) {
    return {};
  }
  QFile f(exePath);
  if (!f.open(QIODevice::ReadOnly)) {
    return {};
  }
  // Installer stubs keep their signature near the start of the PE binary
  const QByteArray head = f.read(1024 * 1024);
  if (head.contains("Inno Setup Setup Data") || head.contains("Inno Setup Messages") ||
      head.contains("JR.Inno.Setup")) {
    return QString("/DIR=\"%1\"").arg(stagingNativeDir);
  }
  if (head.contains("Nullsoft.NSIS.exehead") || head.contains("NullsoftInst")) {
    return QString("/D=%1").arg(stagingNativeDir);
  }
  return {};
}

bool shouldSkipStagingBaseline(const QString& relPath)
{
  QString p = QString(relPath).replace('\\', '/').toLower();
  while (p.startsWith('/')) {
    p.remove(0, 1);
  }
  const QStringList parts = p.split('/', Qt::SkipEmptyParts);
  if (parts.isEmpty()) {
    return false;
  }
  if (parts.size() >= 2 && (parts[1] == "save" || parts[1] == "screenshots")) {
    return true;
  }
  const QString& file = parts.last();
  if (file.endsWith(".log") || file.startsWith("crash-")) {
    return true;
  }
  return false;
}

bool shouldSkipFastStaging(const QString& relPath)
{
  QString p = QString(relPath).replace('\\', '/').toLower();
  while (p.startsWith('/')) {
    p.remove(0, 1);
  }
  // manuals, the SDK, and the extras of an older patch
  for (const char* folder : {"docs/", "patch_extras/", "sdkcontent/", "sdkbinaries/"}) {
    if (p.startsWith(folder)) {
      return true;
    }
  }
  if (p.startsWith("vampire/")) {
    const QString sub = p.mid(8);
    if (sub.startsWith("maps/") || sub.startsWith("sound/") || sub.startsWith("media/")) {
      return true;
    }
    if (!sub.contains('/') && sub.endsWith(".vpk")) {
      return true;
    }
  }
  return false;
}

bool shouldSkipCapturedFile(const QString& relPath)
{
  QString p = QString(relPath).replace('\\', '/').toLower();
  while (p.startsWith('/')) {
    p.remove(0, 1);
  }
  if (p.contains('/')) {
    return false;
  }
  static const QRegularExpression unins("^unins[0-9]{3}\\.(exe|dat|msg)$");
  return unins.match(p).hasMatch() || p == "uninstall.exe" || p == "uninst.exe";
}

bool isStockFile(const QString& relPath)
{
  const QString p = QString(relPath).replace('\\', '/');
  if (!p.contains('/')) {
    return true;
  }
  return QStringList{"Vampire", "Bin", "Docs"}.contains(p.section('/', 0, 0),
                                                         Qt::CaseInsensitive);
}

QStringList filesPatchDeletes()
{
  // SanitizeGameFolders() in the source that comes with the patch
  QStringList files = {"a_basetexture.tth", "vampire.dat", "noseqence.txt"};
  for (const char* f :
       {"loader.dll", "loader.ini", "dbghelp.dll", "dbghelp.ini", "steam.dll"}) {
    files << f << QString("Bin/") + f;
  }
  return files;
}

bool deletesGameFiles(const QString& exe)
{
  QFile f(exe);
  // the names are in the program; the original one does not know this file
  return f.open(QIODevice::ReadOnly) &&
         f.read(16 * 1024 * 1024).contains("noseqence.txt");
}

quint64 fileIdOf(const QString& file)
{
  const HANDLE h = ::CreateFileW(
      QDir::toNativeSeparators(file).toStdWString().c_str(), FILE_READ_ATTRIBUTES,
      FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
      FILE_FLAG_BACKUP_SEMANTICS, nullptr);
  if (h == INVALID_HANDLE_VALUE) {
    return 0;
  }
  BY_HANDLE_FILE_INFORMATION info{};
  const bool ok = ::GetFileInformationByHandle(h, &info) != 0;
  ::CloseHandle(h);
  return ok ? (static_cast<quint64>(info.nFileIndexHigh) << 32) | info.nFileIndexLow : 0;
}

// Qt takes a .lnk for a link and only lists one without a target with "System"
constexpr QDir::Filters Links = QDir::Files | QDir::System | QDir::Hidden;

ShortcutGuard::ShortcutGuard(const QStringList& folders) : m_folders(folders)
{
  for (const QString& folder : folders) {
    for (const QFileInfo& f : QDir(folder).entryInfoList({"*.lnk"}, Links)) {
      m_before[f.absoluteFilePath()] = readAll(f.absoluteFilePath());
    }
  }
}

int ShortcutGuard::restore(const QString& target) const
{
  // a .lnk has the path of its target as UTF-16, as single bytes or both
  const QByteArray wide(reinterpret_cast<const char*>(target.utf16()), target.size() * 2);
  const QByteArray narrow = target.toLocal8Bit();
  int removed             = 0;
  for (const QString& folder : m_folders) {
    for (const QFileInfo& f : QDir(folder).entryInfoList({"*.lnk"}, Links)) {
      const QString path     = f.absoluteFilePath();
      const QByteArray bytes = readAll(path);
      if (!bytes.contains(wide) && !bytes.contains(narrow)) {
        continue;
      }
      if (const auto old = m_before.find(path); old != m_before.end()) {
        QFile out(path);
        if (out.open(QIODevice::WriteOnly)) {
          out.write(*old);
          ++removed;
        }
      } else if (QFile::remove(path)) {
        ++removed;
      }
    }
  }
  return removed;
}

namespace
{
  bool filesEqual(const QString& a, const QString& b)
  {
    QFile fa(a), fb(b);
    if (!fa.open(QIODevice::ReadOnly) || !fb.open(QIODevice::ReadOnly)) {
      return false;
    }
    if (fa.size() != fb.size()) {
      return false;
    }
    constexpr qint64 kChunk = 64 * 1024;
    while (!fa.atEnd()) {
      const QByteArray ba = fa.read(kChunk);
      const QByteArray bb = fb.read(kChunk);
      if (ba != bb) {
        return false;
      }
    }
    return true;
  }
}  // namespace

StagingDiff diffStagingDirectory(const QString& stagingDir,
                                 const QMap<QString, StagingEntry>& baseline)
{
  StagingDiff diff;
  const QDir root(stagingDir);
  for (QDirIterator it(stagingDir, QDir::Files | QDir::Hidden,
                       QDirIterator::Subdirectories);
       it.hasNext();) {
    const QString fullPath = it.next();
    const QString rel      = root.relativeFilePath(fullPath);
    if (shouldSkipCapturedFile(rel)) {
      continue;
    }
    const auto baseIt = baseline.find(rel.toLower());
    if (baseIt == baseline.end()) {
      diff.added.push_back(rel);
      continue;
    }
    const QFileInfo fi = it.fileInfo();
    const bool written =
        !baseIt->staged || fi.size() != baseIt->size ||
        fi.lastModified().toMSecsSinceEpoch() != baseIt->mtimeMs ||
        (baseIt->fileId != 0 && fileIdOf(fullPath) != baseIt->fileId);
    if (!written) {
      continue;
    }
    if (baseIt->stock && !baseIt->sourcePath.isEmpty() &&
        filesEqual(fullPath, baseIt->sourcePath)) {
      continue;
    }
    diff.modified.push_back(rel);
  }
  std::sort(diff.added.begin(), diff.added.end(), [](const QString& a, const QString& b) {
    return a.compare(b, Qt::CaseInsensitive) < 0;
  });
  std::sort(diff.modified.begin(), diff.modified.end(),
            [](const QString& a, const QString& b) {
              return a.compare(b, Qt::CaseInsensitive) < 0;
            });
  return diff;
}

}  // namespace vtmb
