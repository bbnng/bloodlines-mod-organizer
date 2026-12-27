#include "filesorigin.h"
#include "fileentry.h"
#include "fileregister.h"
#include "originconnection.h"
#include "util.h"
#include <filesystem>

namespace MOShared
{

std::wstring tail(const std::wstring& source, const size_t count)
{
  if (count >= source.length()) {
    return source;
  }

  return source.substr(source.length() - count);
}

FilesOrigin::FilesOrigin()
    : m_ID(0), m_Disabled(false), m_Name(), m_Path(), m_Priority(0)
{}

FilesOrigin::FilesOrigin(OriginID ID, const std::wstring& name,
                         const std::wstring& path, int priority,
                         boost::shared_ptr<MOShared::FileRegister> fileRegister,
                         boost::shared_ptr<MOShared::OriginConnection> originConnection)
    : m_ID(ID), m_Disabled(false), m_Name(name), m_Path(path), m_Priority(priority),
      m_FileRegister(fileRegister), m_OriginConnection(originConnection)
{}

void FilesOrigin::setPriority(int priority)
{
  m_Priority = priority;
}

void FilesOrigin::setName(const std::wstring& name)
{
  m_OriginConnection.lock()->changeNameLookup(m_Name, name);

  // change path too
  if (tail(m_Path, m_Name.length()) == m_Name) {
    m_Path = m_Path.substr(0, m_Path.length() - m_Name.length()).append(name);
  }

  m_Name = name;
}

void FilesOrigin::setRedirect(Redirect redirect)
{
  std::scoped_lock lock(m_Mutex);
  m_Redirect = std::move(redirect);
}

std::wstring FilesOrigin::resolveRealPath(std::wstring_view relativePath) const
{
  while (!relativePath.empty() &&
         (relativePath.front() == L'\\' || relativePath.front() == L'/')) {
    relativePath.remove_prefix(1);
  }
  if (relativePath.empty()) {
    return m_Path;
  }

  Redirect redirect;
  {
    std::scoped_lock lock(m_Mutex);
    redirect = m_Redirect;
  }

  if (!redirect.virtualTopLc.empty() && !redirect.realTops.empty()) {
    const auto sep = relativePath.find_first_of(L"\\/");
    const std::wstring_view first =
        (sep == std::wstring_view::npos) ? relativePath : relativePath.substr(0, sep);
    const std::wstring_view tail =
        (sep == std::wstring_view::npos) ? std::wstring_view() : relativePath.substr(sep);
    if (ToLowerCopy(first) == redirect.virtualTopLc) {
      if (redirect.realTops.size() == 1) {
        return m_Path + L"\\" + redirect.realTops[0] + std::wstring(tail);
      }
      std::error_code ec;
      for (const auto& top : redirect.realTops) {
        std::wstring candidate = m_Path + L"\\" + top + std::wstring(tail);
        if (std::filesystem::exists(candidate, ec) && !ec) {
          return candidate;
        }
      }
      return m_Path + L"\\" + redirect.realTops[0] + std::wstring(tail);
    }
  }

  return m_Path + L"\\" + std::wstring(relativePath);
}

std::wstring FilesOrigin::toVirtualPath(std::wstring_view realRelativePath) const
{
  while (!realRelativePath.empty() &&
         (realRelativePath.front() == L'\\' || realRelativePath.front() == L'/')) {
    realRelativePath.remove_prefix(1);
  }
  if (realRelativePath.empty()) {
    return {};
  }

  Redirect redirect;
  {
    std::scoped_lock lock(m_Mutex);
    redirect = m_Redirect;
  }

  if (!redirect.virtualTop.empty() && !redirect.realTops.empty()) {
    const auto sep = realRelativePath.find_first_of(L"\\/");
    const std::wstring_view first = (sep == std::wstring_view::npos)
                                        ? realRelativePath
                                        : realRelativePath.substr(0, sep);
    const std::wstring_view tail  = (sep == std::wstring_view::npos)
                                        ? std::wstring_view()
                                        : realRelativePath.substr(sep);
    const std::wstring firstW(first);
    for (const auto& top : redirect.realTops) {
      if (CaseInsensitiveEqual(firstW, top)) {
        return redirect.virtualTop + std::wstring(tail);
      }
    }
  }

  return std::wstring(realRelativePath);
}

std::vector<FileEntryPtr> FilesOrigin::getFiles() const
{
  std::vector<FileEntryPtr> result;

  {
    std::scoped_lock lock(m_Mutex);

    for (FileIndex fileIdx : m_Files) {
      if (FileEntryPtr p = m_FileRegister.lock()->getFile(fileIdx)) {
        result.push_back(p);
      }
    }
  }

  return result;
}

FileEntryPtr FilesOrigin::findFile(FileIndex index) const
{
  return m_FileRegister.lock()->getFile(index);
}

void FilesOrigin::enable(bool enabled)
{
  DirectoryStats dummy;
  enable(enabled, dummy);
}

void FilesOrigin::enable(bool enabled, DirectoryStats& stats)
{
  if (!enabled) {
    ++stats.originsNeededEnabled;

    std::set<FileIndex> copy;

    {
      std::scoped_lock lock(m_Mutex);
      copy = m_Files;
      m_Files.clear();
    }

    m_FileRegister.lock()->removeOriginMulti(copy, m_ID);
  }

  m_Disabled = !enabled;
}

void FilesOrigin::removeFile(FileIndex index)
{
  std::scoped_lock lock(m_Mutex);

  auto iter = m_Files.find(index);

  if (iter != m_Files.end()) {
    m_Files.erase(iter);
  }
}

bool FilesOrigin::containsArchive(std::wstring archiveName)
{
  std::scoped_lock lock(m_Mutex);

  for (FileIndex fileIdx : m_Files) {
    if (FileEntryPtr p = m_FileRegister.lock()->getFile(fileIdx)) {
      if (p->isFromArchive(archiveName)) {
        return true;
      }
    }
  }

  return false;
}

}  // namespace MOShared
