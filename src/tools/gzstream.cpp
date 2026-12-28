// ============================================================================
// gzstream, C++ iostream classes wrapping the zlib compression library.
// Copyright (C) 2001  Deepak Bandyopadhyay, Lutz Kettner
//
// This library is free software; you can redistribute it and/or
// modify it under the terms of the GNU Lesser General Public
// License as published by the Free Software Foundation; either
// version 2.1 of the License, or (at your option) any later version.
//
// This library is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
// Lesser General Public License for more details.
//
// You should have received a copy of the GNU Lesser General Public
// License along with this library; if not, write to the Free Software
// Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA
// ============================================================================
//
// File          : gzstream.C
// Revision      : $Revision: 1.7 $
// Revision_date : $Date: 2003/01/08 14:41:27 $
// Author(s)     : Deepak Bandyopadhyay, Lutz Kettner
//
// Standard streambuf implementation following Nicolai Josuttis, "The
// Standard C++ Library".
// ============================================================================

#include "gzstream.h"
#include <errno.h>
#include <fcntl.h>   // for open, _wopen and their flags
#include <zlib-ng.h>
#include <string.h>  // for memcpy

#ifdef _WIN32
#include <io.h>      // for _dup, _close, _setmode, _wopen
#include <sys/stat.h> // for _S_IREAD, _S_IWRITE
#else
#include <unistd.h>  // for dup, close
#endif

// ----------------------------------------------------------------------------
// Internal classes to implement gzstream. See header file for user classes.
// ----------------------------------------------------------------------------

// --------------------------------------
// class gzstreambuf:
// --------------------------------------

gzstreambuf* gzstreambuf::open( const char* name, int open_mode) {
    return openWith( open_mode, [name]( const char* fmode) { return zng_gzopen( name, fmode); });
}

gzstreambuf* gzstreambuf::open( const std::filesystem::path& name, int open_mode) {
#ifdef _WIN32
    // zng_gzopen() reads a narrow name in the ANSI code page, but string() is UTF-8
    return openWith( open_mode, [&name]( const char* fmode) { return zng_gzopen_w( name.c_str(), fmode); });
#else
    return open( name.c_str(), open_mode);
#endif
}

long long gzstreambuf::compressedOffset() const {
    return opened ? static_cast<long long>( zng_gzoffset( file)) : -1;
}

template<typename F>
gzstreambuf* gzstreambuf::openWith( int open_mode, F && openFile) {
    if ( is_open())
        return (gzstreambuf*)0;
    mode = open_mode;
    // no append nor read/write mode
    if ((mode & std::ios::ate) || (mode & std::ios::app)
        || ((mode & std::ios::in) && (mode & std::ios::out)))
        return (gzstreambuf*)0;
    char  fmode[10];
    char* fmodeptr = fmode;
    if ( mode & std::ios::in)
        *fmodeptr++ = 'r';
    else if ( mode & std::ios::out)
        *fmodeptr++ = 'w';
    *fmodeptr++ = 'b';
    *fmodeptr++ = '6';
    *fmodeptr = '\0';
    file = openFile( fmode);
    if (file == 0)
        return (gzstreambuf*)0;
    opened = 1;
    failed = false;
    return this;
}

gzstreambuf* gzstreambuf::create( const std::filesystem::path& name, std::error_code& error) {
    error.clear();
    if ( is_open()) {
        error = std::make_error_code( std::errc::device_or_resource_busy);
        return (gzstreambuf*)0;
    }
#ifdef _WIN32
    const int fd = _wopen( name.c_str(), _O_WRONLY | _O_CREAT | _O_EXCL | _O_BINARY | _O_NOINHERIT,
                           _S_IREAD | _S_IWRITE);
#else
    const int fd = ::open( name.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
#endif
    if ( fd < 0) {
        error = std::error_code( errno, std::generic_category());
        return (gzstreambuf*)0;
    }
    if ( openWith( std::ios::out, [fd]( const char* fmode) { return zng_gzdopen( fd, fmode); }))
        return this;
    // zlib-ng is out of memory: leave neither the descriptor nor the empty file
#ifdef _WIN32
    _close( fd);
#else
    ::close( fd);
#endif
    std::error_code ignored;
    std::filesystem::remove( name, ignored);
    error = std::make_error_code( std::errc::not_enough_memory);
    return (gzstreambuf*)0;
}

gzstreambuf* gzstreambuf::open( int fd) {
    if ( is_open())
        return (gzstreambuf*)0;
    file = zng_gzdopen( fd, "rb");
    if (file == 0)
        return (gzstreambuf*)0;
    mode = std::ios::in;
    opened = 1;
    failed = false;
    return this;
}

gzstreambuf * gzstreambuf::close() {
    if ( is_open()) {
        sync();
        opened = 0;
        if ( zng_gzclose( file) == Z_OK)
            return this;
    }
    return (gzstreambuf*)0;
}

int gzstreambuf::underflow() { // used for input buffer only
    if ( gptr() && ( gptr() < egptr()))
        return * reinterpret_cast<unsigned char *>( gptr());

    if ( ! (mode & std::ios::in) || ! opened)
        return EOF;
    // Josuttis' implementation of inbuf
    int n_putback = gptr() - eback();
    if ( n_putback > 4)
        n_putback = 4;
    // the put-back area and its source can overlap: memmove (ASan: memcpy-param-overlap)
    char * buf = buffer.data();
    memmove( buf + (4 - n_putback), gptr() - n_putback, n_putback);

    int num = zng_gzread( file, buf+4, bufferSize-4);
    if (num <= 0) { // ERROR or EOF
        if (num < 0)
            failed = true;
        return EOF;
    }

    // reset buffer pointers
    setg( buf + (4 - n_putback),   // beginning of putback area
          buf + 4,                 // read position
          buf + 4 + num);          // end of buffer

    // return next character
    return * reinterpret_cast<unsigned char *>( gptr());
}

int gzstreambuf::flush_buffer() {
    // Separate the writing of the buffer from overflow() and
    // sync() operation.
    int w = pptr() - pbase();
    if ( zng_gzwrite( file, pbase(), w) != w)
        return EOF;
    pbump( -w);
    return w;
}

int gzstreambuf::overflow( int c) { // used for output buffer only
    if ( ! ( mode & std::ios::out) || ! opened)
        return EOF;
    if (c != EOF) {
        *pptr() = c;
        pbump(1);
    }
    if ( flush_buffer() == EOF)
        return EOF;
    return c;
}

int gzstreambuf::sync() {
    // Changed to use flush_buffer() instead of overflow( EOF)
    // which caused improper behavior with std::endl and flush(),
    // bug reported by Vincent Ricard.
    if ( pptr() && pptr() > pbase()) {
        if ( flush_buffer() == EOF)
            return -1;
    }
    return 0;
}

// --------------------------------------
// class gzstreambase:
// --------------------------------------

gzstreambase::gzstreambase( const char* name, int mode) {
    init( &buf);
    open( name, mode);
}

gzstreambase::gzstreambase( const std::filesystem::path& name, int mode) {
    init( &buf);
    open( name, mode);
}

gzstreambase::~gzstreambase() {
    buf.close();
}

void gzstreambase::open( const char* name, int open_mode) {
    if ( ! buf.open( name, open_mode))
        clear( rdstate() | std::ios::badbit);
}

void gzstreambase::open( const std::filesystem::path& name, int open_mode) {
    if ( ! buf.open( name, open_mode))
        clear( rdstate() | std::ios::badbit);
}

void gzstreambase::close() {
    if ( buf.is_open())
        if ( ! buf.close())
            clear( rdstate() | std::ios::badbit);
}


/* T is const char * or std::filesystem::path */
template<typename T>
static std::unique_ptr<std::istream> openGzFileAs(const T & name)
{
  auto gz = std::make_unique<igzstream>(name);

  // Do NOT ask gz->good()/gz->fail() here: gzstreambase's constructor
  // correctly sets badbit when gzstreambuf::open() fails, but igzstream
  // multiply-inherits gzstreambase and std::istream from the shared virtual
  // base std::ios. Base initialisers run in declaration order, so after
  // gzstreambase's constructor sets badbit, std::istream's own constructor
  // runs init(&buf), which resets rdstate() to goodbit because the streambuf
  // pointer is non-null -- silently wiping the badbit that was just set.
  // Asking gzstreambuf directly whether it actually opened sidesteps that
  // construction-order trap entirely.
  if (!gz->rdbuf()->is_open())
  {
    auto file = std::make_unique<std::ifstream>(name);
    if (file->is_open())
      return file;

    // Neither zlib-ng nor a plain read could open the file. Returning gz here
    // would hand back a non-null stream that reads zero bytes, which a
    // caller cannot tell apart from a file that is genuinely empty.
    return nullptr;
  }

  return gz;
}

std::unique_ptr<std::istream> openGzFile(const char * name)
{
  return openGzFileAs(name);
}

std::unique_ptr<std::istream> openGzFile(const std::filesystem::path & path)
{
  return openGzFileAs(path);
}

bool gzDataDamaged(const std::istream & in)
{
  const auto * gz = dynamic_cast<const igzstream *>(&in);
  return gz && gz->readFailed();
}

std::unique_ptr<igzstream> openGzDescriptor(int fd)
{
  // Windows numbers the stdin of a GUI program started without one -2
  if (fd < 0)
    return nullptr;

  // zng_gzclose() closes the descriptor zng_gzdopen() was given, so it gets a
  // duplicate. On Windows that one reads in binary mode: text mode turns CR LF
  // into LF and ends at the first ^Z, which corrupts compressed data. The mode
  // belongs to the descriptor, so the caller's stays as it was.
#ifdef _WIN32
  const int own = _dup(fd);
  if (own < 0)
    return nullptr;
  _setmode(own, _O_BINARY);
#else
  const int own = dup(fd);
  if (own < 0)
    return nullptr;
#endif

  auto gz = std::make_unique<igzstream>();
  if (!gz->rdbuf()->open(own))
  {
#ifdef _WIN32
    _close(own);
#else
    close(own);
#endif
    return nullptr;
  }

  return gz;
}
