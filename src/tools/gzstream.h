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
// File          : gzstream.h
// Revision      : $Revision: 1.5 $
// Revision_date : $Date: 2002/04/26 23:30:15 $
// Author(s)     : Deepak Bandyopadhyay, Lutz Kettner
//
// Standard streambuf implementation following Nicolai Josuttis, "The
// Standard C++ Library".
// ============================================================================

#ifndef GZSTREAM_H
#define GZSTREAM_H

// standard C++ with new header file names and std:: namespace
#include <iostream>
#include <fstream>
#include <memory>
#include <filesystem>
#include <system_error>
#include <vector>

struct gzFile_s;

// ----------------------------------------------------------------------------
// Internal classes to implement gzstream. See below for user classes.
// ----------------------------------------------------------------------------

class gzstreambuf : public std::streambuf {
private:
    static const int bufferSize = 4 + 65536; // 4-byte putback area + 64 KiB I/O buffer

    gzFile_s *        file;               // file handle for compressed file
    std::vector<char> buffer;             // data buffer
    char              opened;             // open/close state of stream
    int               mode;               // I/O mode
    bool              failed;             // a zng_gzread() returned an error

    int flush_buffer();
    template<typename F>
    gzstreambuf* openWith( int open_mode, F && openFile);
public:
    gzstreambuf() : file(nullptr), buffer(bufferSize), opened(0), mode(0), failed(false) {
        char * buf = buffer.data();
        setp( buf, buf + (bufferSize-1));
        setg( buf + 4,     // beginning of putback area
              buf + 4,     // read position
              buf + 4);    // end position
        // ASSERT: both input & output capabilities will not be used together
    }
    int is_open() { return opened; }
    // both end the input with EOF; this tells damaged data from its end
    bool readFailed() const { return failed; }
    // how far into the file the input is, in the file's own (compressed)
    // bytes; -1 when that is unknown: not open, or not a file one can seek in
    long long compressedOffset() const;
    gzstreambuf* open( const char* name, int open_mode);
    // on Windows this opens any name, the one above only names in the ANSI
    // code page
    gzstreambuf* open( const std::filesystem::path& name, int open_mode);
    // for writing a file that does not exist yet, which only its owner may
    // read; error says why it failed (std::errc::file_exists: the name is taken)
    gzstreambuf* create( const std::filesystem::path& name, std::error_code& error);
    // for reading; on success the stream owns fd: close() closes it
    gzstreambuf* open( int fd);
    gzstreambuf* close();
    ~gzstreambuf() { close(); }

    virtual int     overflow( int c = EOF);
    virtual int     underflow();
    virtual int     sync();
};

class gzstreambase : virtual public std::ios {
protected:
    gzstreambuf buf;
public:
    gzstreambase() { init(&buf); }
    gzstreambase( const char* name, int open_mode);
    gzstreambase( const std::filesystem::path& name, int open_mode);
    ~gzstreambase();
    void open( const char* name, int open_mode);
    void open( const std::filesystem::path& name, int open_mode);
    void close();
    gzstreambuf* rdbuf() { return &buf; }
};

// ----------------------------------------------------------------------------
// User classes. Use igzstream and ogzstream analogously to ifstream and
// ofstream respectively. They read and write files based on the zng_gz*
// function interface of zlib-ng. Files are compatible with gzip compression.
// ----------------------------------------------------------------------------

class igzstream : public gzstreambase, public std::istream {
public:
    igzstream() : std::istream( &buf) {}
    igzstream( const char* name, int open_mode = std::ios::in)
        : gzstreambase( name, open_mode), std::istream( &buf) {}
    igzstream( const std::filesystem::path& name, int open_mode = std::ios::in)
        : gzstreambase( name, open_mode), std::istream( &buf) {}
    // cppcheck-suppress duplInheritedMember
    gzstreambuf* rdbuf() { return gzstreambase::rdbuf(); }
    bool readFailed() const { return buf.readFailed(); }
    // cppcheck-suppress duplInheritedMember
    void open( const char* name, int open_mode = std::ios::in) {
        gzstreambase::open( name, open_mode);
    }
    // cppcheck-suppress duplInheritedMember
    void open( const std::filesystem::path& name, int open_mode = std::ios::in) {
        gzstreambase::open( name, open_mode);
    }
};

class ogzstream : public gzstreambase, public std::ostream {
public:
    ogzstream() : std::ostream( &buf) {}
    ogzstream( const char* name, int mode = std::ios::out)
        : gzstreambase( name, mode), std::ostream( &buf) {}
    ogzstream( const std::filesystem::path& name, int mode = std::ios::out)
        : gzstreambase( name, mode), std::ostream( &buf) {}
    // cppcheck-suppress duplInheritedMember
    gzstreambuf* rdbuf() { return gzstreambase::rdbuf(); }
    // cppcheck-suppress duplInheritedMember
    void open( const char* name, int open_mode = std::ios::out) {
        gzstreambase::open( name, open_mode);
    }
    // cppcheck-suppress duplInheritedMember
    void open( const std::filesystem::path& name, int open_mode = std::ios::out) {
        gzstreambase::open( name, open_mode);
    }
};


// this function opens the named file through zlib-ng's zng_gzopen(), which also
// transparently reads plain, uncompressed files; a plain std::ifstream is
// tried as a fallback if that fails.
// Returns nullptr if the file could not be opened at all (e.g. it does not
// exist) -- callers MUST check for that before using the returned stream.
// On Windows the narrow name is read in the ANSI code page, as main() gets
// it; use the path for any other name.
std::unique_ptr<std::istream> openGzFile(const char * name);
std::unique_ptr<std::istream> openGzFile(const std::filesystem::path & path);

// the same for an open descriptor: reads compressed or plain data through a
// duplicate of it, so fd itself stays open and keeps its mode. Returns nullptr
// if fd is not an open descriptor. Always a gzip stream, which can say
// whether its data was damaged (rdbuf()->readFailed()).
std::unique_ptr<igzstream> openGzDescriptor(int fd);

// `in` is a gzip stream that ended because its data is damaged, not because
// it is over: to be asked at its end, which looks the same otherwise.
bool gzDataDamaged(const std::istream & in);

#endif
