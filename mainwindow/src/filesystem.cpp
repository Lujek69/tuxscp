// SPDX-License-Identifier: GPL-3.0-or-later
#include "filesystem.h"
#include "config.h"

#include <QCoreApplication>
#include <QDir>
#include <QSet>
#include <QImageReader>
#include <QPointer>
#include <QThreadPool>
#include <QFileIconProvider>
#include <QFileInfo>
#include <QDirIterator>
#include <QMimeDatabase>
#include <QTimer>
#include <cerrno>
#include <cstring>
#include <sys/stat.h>
#include <unistd.h>

QString FileSystem::parentOf(const QString & path)
{
  if (path == "/" || path.isEmpty())
    return "/";
  QString p = path;
  while (p.size() > 1 && p.endsWith('/'))
    p.chop(1);
  const int i = p.lastIndexOf('/');
  return i <= 0 ? QStringLiteral("/") : p.left(i);
}

QString FileSystem::join(const QString & dir, const QString & name)
{
  if (name == "..")
    return parentOf(dir);
  return dir.endsWith('/') ? dir + name : dir + '/' + name;
}

QString LocalFileSystem::homeDirectory() const
{
  return QDir::homePath();
}

void LocalFileSystem::list(const QString & path)
{
  QDir dir(path);
  if (!dir.exists() || !dir.isReadable())
  {
    emit failed(path, tr("Cannot open directory \"%1\".").arg(path));
    return;
  }
  static QFileIconProvider icons;
  static QMimeDatabase mime;
  QVector<DirEntry> out;
  const auto list = dir.entryInfoList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System);
  out.reserve(list.size());
  for (const QFileInfo & fi : list)
  {
    DirEntry e;
    e.Name = fi.fileName();
    e.IsDir = fi.isDir();
    e.IsHidden = e.Name.startsWith('.');
    e.IsLink = fi.isSymLink();
    e.Size = e.IsDir ? 0 : fi.size();
    e.Modified = fi.lastModified();
    struct stat st;
    const QByteArray native = QFile::encodeName(fi.absoluteFilePath());
    if (::lstat(native.constData(), &st) == 0)
      e.Mode = st.st_mode & 07777;
    e.Rights = DirModel::rightsFromMode(e.Mode);
    e.Owner = fi.owner();
    e.Group = fi.group();
    if (fi.isSymLink())
      e.LinkTarget = fi.symLinkTarget();
    e.Type = mime.mimeTypeForFile(fi, QMimeDatabase::MatchExtension).comment();
    e.Icon = icons.icon(fi);
    out.append(e);
  }
  emit listed(QDir::cleanPath(dir.absolutePath()), out);
}

QImage FileSystem::thumbnailFromFile(const QString & file, int size)
{
  QImageReader reader(file);
  reader.setAutoTransform(true);
  const QSize original = reader.size();
  if (original.isValid())
    reader.setScaledSize(original.scaled(size, size, Qt::KeepAspectRatio).boundedTo(original));
  QImage image = reader.read();
  if (!image.isNull() && (image.width() > size || image.height() > size))
    image = image.scaled(size, size, Qt::KeepAspectRatio, Qt::SmoothTransformation);
  return image;
}

bool FileSystem::isThumbnailCandidate(const QString & name)
{
  static const QSet<QByteArray> formats = [] {
    QSet<QByteArray> f;
    for (const QByteArray & b : QImageReader::supportedImageFormats())
      f.insert(b.toLower());
    f.remove("pdf");
    f.remove("svg");   // wektorowe – rysowanie bywa kosztowne; WinSCP też ich nie miniaturyzuje
    f.remove("svgz");
    return f;
  }();
  const int dot = int(name.lastIndexOf('.'));
  return dot > 0 && formats.contains(name.mid(dot + 1).toLower().toLatin1());
}

// Miniatury lokalne w wątku z puli; nowe żądanie (zmiana katalogu) przerywa poprzednie
void LocalFileSystem::requestThumbnails(const QString & dir, const QStringList & names, int size)
{
  const int generation = ++*FThumbGeneration;
  QPointer<LocalFileSystem> self(this);
  auto counter = FThumbGeneration;
  QThreadPool::globalInstance()->start([self, counter, generation, dir, names, size] {
    for (const QString & name : names)
    {
      if (*counter != generation)
        return;
      const QImage image = thumbnailFromFile(FileSystem::join(dir, name), size);
      if (image.isNull())
        continue;
      QMetaObject::invokeMethod(qApp, [self, counter, generation, dir, name, image] {
        if (self && *counter == generation)
          emit self->thumbnailReady(dir, name, image);
      }, Qt::QueuedConnection);
    }
  });
}

void LocalFileSystem::cancelThumbnails()
{
  ++*FThumbGeneration;
}

bool LocalFileSystem::usesTrash() const
{
  return config().DeleteToRecycleBin;
}

int LocalFileSystem::finish(const QString & error)
{
  const int id = nextOperationId();
  QTimer::singleShot(0, this, [this, id, error] { emit operationFinished(id, error); });
  return id;
}

// Lokalnie usuwamy do kosza (jak DeleteToRecycleBin w WinSCP), a gdy kosz niedostępny – trwale
int LocalFileSystem::remove(const QStringList & paths)
{
  QStringList failed;
  for (const QString & p : paths)
  {
    if (usesTrash() && QFile::moveToTrash(p))
      continue;
    const QFileInfo fi(p);
    const bool ok = (fi.isDir() && !fi.isSymLink()) ? QDir(p).removeRecursively() : QFile::remove(p);
    if (!ok)
      failed << p;
  }
  return finish(failed.isEmpty() ? QString() : tr("Cannot delete file '%1'.").arg(failed.join("', '")));
}

int LocalFileSystem::rename(const QString & from, const QString & to)
{
  if (QFileInfo::exists(to))
    return finish(tr("File or folder '%1' already exists.").arg(QFileInfo(to).fileName()));
  return finish(QFile::rename(from, to) ? QString()
                                        : tr("Cannot rename file or directory '%1'.").arg(QFileInfo(from).fileName()));
}

int LocalFileSystem::createDirectory(const QString & path, int mode)
{
  const QByteArray n = QFile::encodeName(path);
  if (::mkdir(n.constData(), mode < 0 ? 0777 : mode_t(mode)) != 0)
    return finish(tr("Cannot create folder '%1'.").arg(path) + "\n\n" + QString::fromLocal8Bit(strerror(errno)));
  if (mode >= 0)
    ::chmod(n.constData(), mode_t(mode));   // bez wpływu umask, jak przy jawnym ustawieniu w WinSCP
  return finish(QString());
}

int LocalFileSystem::createLink(const QString & link, const QString & target, bool hard)
{
  const QByteArray l = QFile::encodeName(link), t = QFile::encodeName(target);
  if ((hard ? ::link(t.constData(), l.constData()) : ::symlink(t.constData(), l.constData())) != 0)
    return finish(tr("Cannot create link '%1'.").arg(link) + "\n\n" + QString::fromLocal8Bit(strerror(errno)));
  return finish(QString());
}

static bool chmodOne(const QString & path, quint32 setBits, quint32 clearBits, bool addX)
{
  struct stat st;
  const QByteArray n = QFile::encodeName(path);
  if (::lstat(n.constData(), &st) != 0 || S_ISLNK(st.st_mode))
    return true;   // dowiązań nie zmieniamy
  quint32 m = (st.st_mode & 07777 & ~clearBits) | setBits;
  if (addX && S_ISDIR(st.st_mode))
    m |= ((m & 0444) >> 2);   // "Add X to directories": x tam, gdzie jest r
  return ::chmod(n.constData(), mode_t(m)) == 0;
}

int LocalFileSystem::changeMode(const QStringList & paths, quint32 setBits, quint32 clearBits, bool recursive,
                                bool addX, const QString &, const QString &)
{
  QStringList failed;
  for (const QString & p : paths)
  {
    if (!chmodOne(p, setBits, clearBits, addX))
      failed << p;
    if (recursive && QFileInfo(p).isDir() && !QFileInfo(p).isSymLink())
    {
      QDirIterator it(p, QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System,
                      QDirIterator::Subdirectories);
      while (it.hasNext())
        if (!chmodOne(it.next(), setBits, clearBits, addX))
          failed << it.filePath();
    }
  }
  return finish(failed.isEmpty() ? QString() : tr("Cannot change properties of file '%1'.").arg(failed.first()));
}

int LocalFileSystem::calculateSize(const QStringList & paths)
{
  qint64 bytes = 0;
  int files = 0, dirs = 0;
  for (const QString & p : paths)
  {
    const QFileInfo fi(p);
    if (!fi.isDir())
    {
      bytes += fi.size();
      ++files;
      continue;
    }
    ++dirs;
    QDirIterator it(p, QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System,
                    QDirIterator::Subdirectories);
    while (it.hasNext())
    {
      const QFileInfo c(it.next());
      if (c.isDir() && !c.isSymLink()) ++dirs;
      else { ++files; bytes += c.size(); }
    }
  }
  const int id = nextOperationId();
  QTimer::singleShot(0, this, [=] { emit sizeCalculated(id, bytes, files, dirs); });
  return id;
}
