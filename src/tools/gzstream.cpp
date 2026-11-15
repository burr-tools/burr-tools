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
#include <string.h>  // for memcpy
#include <algorithm>

#ifdef _WIN32
#include <io.h>      // for _dup, _close, _setmode
#include <fcntl.h>   // for _O_BINARY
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
    *fmodeptr++ = '9';
    *fmodeptr = '\0';
    file = gzopen( name, fmode);
    if (file == 0)
        return (gzstreambuf*)0;
    // zlib's own buffer, 8 KiB by default: a saved puzzle runs to hundreds
    // of megabytes uncompressed, quicker read and written in bigger pieces
    gzbuffer( file, 128 * 1024);
    opened = 1;
    failed = false;
    return this;
}

gzstreambuf* gzstreambuf::open( int fd) {
    if ( is_open())
        return (gzstreambuf*)0;
    file = gzdopen( fd, "rb");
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
        if ( gzclose( file) == Z_OK)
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
    memmove( buffer + (4 - n_putback), gptr() - n_putback, n_putback);

    int num = gzread( file, buffer+4, bufferSize-4);
    if (num <= 0) { // ERROR or EOF
        if (num < 0)
            failed = true;
        return EOF;
    }

    // reset buffer pointers
    setg( buffer + (4 - n_putback),   // beginning of putback area
          buffer + 4,                 // read position
          buffer + 4 + num);          // end of buffer

    // return next character
    return * reinterpret_cast<unsigned char *>( gptr());
}

std::streamsize gzstreambuf::xsgetn( char* s, std::streamsize n) {
    // what the buffer holds first, then the rest straight into s
    std::streamsize done = 0;
    if ( gptr() && gptr() < egptr()) {
        done = std::min<std::streamsize>( n, egptr() - gptr());
        memcpy( s, gptr(), size_t(done));
        gbump( int(done));
    }
    if ( done == n || ! (mode & std::ios::in) || ! opened)
        return done;
    // a small rest through the buffer, as underflow() reads
    if ( n - done < bufferSize)
        return done + std::streambuf::xsgetn( s + done, n - done);
    while ( done < n) {
        const unsigned chunk = unsigned( std::min<std::streamsize>( n - done, 1 << 30));
        const int num = gzread( file, s + done, chunk);
        if ( num <= 0)
            break;
        done += num;
    }
    // the put-back area keeps the last characters read, as underflow() does
    const std::streamsize back = std::min<std::streamsize>( done, 4);
    memcpy( buffer + (4 - back), s + done - back, size_t(back));
    setg( buffer + (4 - back), buffer + 4, buffer + 4);
    return done;
}

int gzstreambuf::flush_buffer() {
    // Separate the writing of the buffer from overflow() and
    // sync() operation.
    int w = pptr() - pbase();
    if ( gzwrite( file, pbase(), w) != w)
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

gzstreambase::~gzstreambase() {
    buf.close();
}

void gzstreambase::open( const char* name, int open_mode) {
    if ( ! buf.open( name, open_mode))
        clear( rdstate() | std::ios::badbit);
}

void gzstreambase::close() {
    if ( buf.is_open())
        if ( ! buf.close())
            clear( rdstate() | std::ios::badbit);
}


std::unique_ptr<std::istream> openGzFile(const char * name)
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

    // Neither zlib nor a plain read could open the file. Returning gz here
    // would hand back a non-null stream that reads zero bytes, which a
    // caller cannot tell apart from a file that is genuinely empty.
    return nullptr;
  }

  return gz;
}

std::unique_ptr<std::istream> openGzFile(const std::filesystem::path & path)
{
  return openGzFile(path.string().c_str());
}

std::unique_ptr<igzstream> openGzDescriptor(int fd)
{
  // Windows numbers the stdin of a GUI program started without one -2
  if (fd < 0)
    return nullptr;

  // gzclose() closes the descriptor gzdopen() was given, so it gets a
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
