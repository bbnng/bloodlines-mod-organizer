#include "vtmbconflicts.h"
#include "vtmbfiles.h"

#include "../shared/directoryentry.h"
#include "../shared/fileentry.h"
#include "../shared/fileregister.h"
#include "../shared/filesorigin.h"
#include <memory>
#include <mutex>
#include <unordered_map>

using namespace MOShared;

namespace vtmb
{

namespace
{
  struct Place
  {
    FileIndex file;
    int layer;
  };

  // the files that stand for the same game file, only where there is more than one
  struct Links
  {
    std::uint64_t revision = 0;
    std::unordered_map<FileIndex, std::shared_ptr<std::vector<Place>>> groups;
  };

  void collect(const DirectoryEntry& dir, const QString& path, OriginID game,
               std::unordered_map<QString, std::vector<Place>>& all)
  {
    dir.forEachFile([&](const FileEntry& f) {
      // files only the game itself has are no conflict
      if (f.getOrigin() != game) {
        const auto g = gameFile(path + QString::fromStdWString(f.getName()));
        if (!g.key.isEmpty()) {
          all[g.key].push_back({f.getIndex(), g.layer});
        }
      }
      return true;
    });
    dir.forEachDirectory([&](const DirectoryEntry& d) {
      collect(d, path + QString::fromStdWString(d.getName()) + "/", game, all);
      return true;
    });
  }

  OriginID gameOrigin(const DirectoryEntry& root)
  {
    return root.originExists(L"data") ? root.getOriginByName(L"data").getID()
                                      : InvalidOriginID;
  }

  std::shared_ptr<const Links> links(const DirectoryEntry& root)
  {
    static std::mutex mutex;
    static std::shared_ptr<const Links> last;

    const auto revision = const_cast<DirectoryEntry&>(root).getFileRegister()->revision();
    std::scoped_lock lock(mutex);
    if (last && last->revision == revision) {
      return last;
    }

    auto l      = std::make_shared<Links>();
    l->revision = revision;
    std::unordered_map<QString, std::vector<Place>> all;
    const OriginID game = gameOrigin(root);
    for (const wchar_t* top : {L"Bin", L"Unofficial_Patch", L"Vampire"}) {
      if (const auto* d = root.findSubDirectory(top)) {
        collect(*d, QString::fromWCharArray(top) + "/", game, all);
      }
    }
    for (auto& [key, places] : all) {
      if (places.size() > 1) {
        auto group = std::make_shared<std::vector<Place>>(std::move(places));
        for (const Place& p : *group) {
          l->groups[p.file] = group;
        }
      }
    }
    last = l;
    return l;
  }
}  // namespace

int Providers::place(OriginID id) const
{
  if (id == origin) {
    return static_cast<int>(alternatives.size());
  }
  for (std::size_t i = 0; i < alternatives.size(); ++i) {
    if (alternatives[i].originID() == id) {
      return static_cast<int>(i);
    }
  }
  return -1;
}

Providers providers(const DirectoryEntry& root, const FileEntry& file, OriginID self)
{
  Providers p;
  p.origin       = file.getOrigin(p.archive);
  p.alternatives = file.getAlternatives();

  const auto all = links(root);
  const auto it  = all->groups.find(file.getIndex());
  if (it == all->groups.end()) {
    return p;
  }

  struct One
  {
    OriginID origin;
    DataArchiveOrigin archive;
    int layer, priority;

  };
  std::vector<One> v;
  const OriginID game = gameOrigin(root);
  for (const Place& place : *it->second) {
    const auto f = root.getFileByIndex(place.file);
    if (!f) {
      continue;
    }
    const bool here = place.file == file.getIndex();
    const auto add  = [&](OriginID id, const DataArchiveOrigin& archive) {
      // the game's own copy is no mod; of the mod itself only this file counts
      if (id != game && (id != self || here)) {
        v.push_back({id, archive, place.layer, root.getOriginByID(id).getPriority()});
      }
    };
    for (const auto& a : f->getAlternatives()) {
      add(a.originID(), a.archive());
    }
    add(f->getOrigin(), f->getArchive());
  }
  std::stable_sort(v.begin(), v.end(), [](const One& a, const One& b) {
    return a.layer != b.layer ? a.layer < b.layer : a.priority < b.priority;
  });

  // a mod counts once, where it is strongest
  std::set<OriginID> seen;
  std::vector<One> kept;
  for (auto i = v.rbegin(); i != v.rend(); ++i) {
    if (seen.insert(i->origin).second) {
      kept.insert(kept.begin(), *i);
    }
  }
  if (kept.empty()) {
    return p;
  }

  p.origin  = kept.back().origin;
  p.archive = kept.back().archive.isValid();
  p.alternatives.clear();
  for (std::size_t i = 0; i + 1 < kept.size(); ++i) {
    p.alternatives.emplace_back(kept[i].origin, kept[i].archive);
  }
  return p;
}

}  // namespace vtmb
