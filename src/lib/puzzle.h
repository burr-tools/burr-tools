/* BurrTools
 *
 * BurrTools is the legal property of its developers, whose
 * names are listed in the COPYRIGHT file, which is included
 * within the source distribution.
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.

 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.

 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 59 Temple Place - Suite 330, Boston, MA  02111-1307, USA.
 */
#ifndef __PUZZLE_H__
#define __PUZZLE_H__

/** @ file
 * Contains the definitions for the puzzle class
 */

#include "bt_assert.h"

#include <stdint.h>
#include <vector>
#include <string>
#include <memory>
#include <filesystem>
#include <map>
#include <optional>
#include <utility>

#include "rotationgeometry.h"
#include "../tools/xml.h"

class voxel_c;
class gridType_c;
class problem_c;
class solution_c;
class xmlWriter_c;
#include <iosfwd>
namespace pugi { class xml_node; }

/** The file format puzzle_c::save writes (design/2026-11-22-xml-format-v3.md,
 *  section 2.4). */
enum class puzzleSaveFormat_e {
  Auto,   ///< v3 (in the v2 envelope) when only v3 keeps the puzzle, else v2
  V2,     ///< the released format; refused for what only v3 keeps
  V3,     ///< v3 in the v2 envelope
};

/**
 * This class defines the puzzle.
 * A puzzle is a collection of shapes and a set of problems associated
 * with these shapes and finally the colour used for colour constraint colours
 */
class puzzle_c {

private:

  /** The gridtype of the puzzle.
   * each puzzle has exactly one grid type, this is it
   * normally it doesn't change, except if you convert
   * a puzzle of one grid type into an other with a converter
   */
  std::unique_ptr<gridType_c> gt;

  /**
   * The vector with the shapes
   */
  std::vector<std::unique_ptr<voxel_c>> shapes;

  /**
   * the vector with the problems
   */
  std::vector<std::unique_ptr<problem_c>> problems;

  /** The constraint colours.
   * there can be many colours to constrain the placement of pieces
   * these are the actual colours used to display them
   * the red part is in the lowest 8 bit, followed by green and blue in the
   * highest part
   */
  std::vector<uint32_t> colors;

  /**
   * The pieces' actual play and bevel (rotationGeometry::model_t): the
   * pieces as they are, or will be, printed or cut. A property of the
   * puzzle, as shapes are shared between problems: rotation moves are
   * checked against it, and the STL export makes it. Unset, the default
   * applies (rotationSettings_t::model). What a problem needs follows from
   * its solutions' measured play (solution_c::getPlay), not from this.
   */
  std::optional<rotationGeometry::model_t> rotationModel;

  /**
   * some information about the puzzle
   * no format is forced its free for the user
   */
  std::string comment;

  /**
   * bool to signify if the comment should open on load.
   * so when the gui loads a puzzle where this is true, it
   * will always display the comment.
   */
  bool commentPopup;

  /* the program and version a loaded v3 file names as its writer, and
   * where that program can be downloaded; in memory only (a save writes
   * this program's) */
  std::string writerName, writerVersion, writerUrl;

public:

  /**
   * copy constructor this will NOT copy the labels and solutions of
   * the problems.
   */
  puzzle_c(const puzzle_c * orig);

  /**
   * Constructor for empty puzzle. no shape, no problem and no colours
   * ownership of the given gridtype is taken over, the memory
   * is freed on destruction of this class
   */
  puzzle_c(gridType_c * g);
  puzzle_c(std::unique_ptr<gridType_c> g);

  /**
   * load the puzzle from a released v1 or v2 XML file; load() reads v3 as
   * well.
   */
  puzzle_c(const pugi::xml_node & node);

  /** load the puzzle from an XML stream (already decompressed) */
  static std::unique_ptr<puzzle_c> load(std::istream & in);

  /** default stream size (bytes) above which load() streams `<solutions>` in chunks */
  static constexpr size_t kDefaultChunkThreshold = 2 * 1024 * 1024;

  /** load the puzzle from an XML stream, streaming `<solutions>` in chunks when
   *  the uncompressed stream exceeds chunkThreshold bytes (0 disables chunking) */
  static std::unique_ptr<puzzle_c> load(std::istream & in, size_t chunkThreshold);

  /** load the puzzle from a file (handles gzip and uncompressed), any
   *  format: v3 (standalone or in the v2 envelope) or a released v1 or v2.
   *  Throws xmlParserException_c for a file it cannot read. */
  static std::unique_ptr<puzzle_c> load(const std::filesystem::path & filename);

  /** save the puzzle, uncompressed, in the given format */
  void save(std::ostream & out, puzzleSaveFormat_e format = puzzleSaveFormat_e::Auto) const;

  /** Save the puzzle to a gzip-compressed XML file. It is written to a copy
   *  first, beside the file or, in a folder that cannot be written to, in
   *  the system's temporary folder, and then copied over the file, so that
   *  a save that fails leaves the previous file as it was. Throws
   *  std::runtime_error when the file could not be written (and passes on
   *  what the writer throws). Only when copying over the file fails part
   *  way is the file damaged: then the complete copy is kept, the message
   *  names it, and so does *keptCopy (if given; else it is cleared). */
  void save(const std::filesystem::path & filename, puzzleSaveFormat_e format = puzzleSaveFormat_e::Auto,
            std::filesystem::path * keptCopy = nullptr) const;
  void saveV3(const std::filesystem::path & filename) const { save(filename, puzzleSaveFormat_e::V3); }

  /** whether the puzzle holds what only a v3 file keeps (v3::needsV3 says
   *  what that is) */
  bool needsV3(void) const;

  /**
   * Destructor.
   * Deletes all the shapes and problems in the puzzle
   */
  ~puzzle_c(void);

  /** \name some functions to get the current set grid type for this puzzle */
  //@{
  const gridType_c * getGridType(void) const { return gt.get(); }
  gridType_c * getGridType(void) { return gt.get(); }
  //@}


  /** \name shape handling */
  //@{
  /** Add the given shape to the puzzle.
   * The space is taken over, and freed when the puzzle is destroyed
   * Returns the index of the new shape
   */
  unsigned int addShape(std::unique_ptr<voxel_c> p);
  unsigned int addShape(voxel_c * p);
  /** add an empty shape of the given size return the index of the new shape */
  unsigned int addShape(unsigned int sx, unsigned int sy, unsigned int sz);
  /** return how many shapes there are in the puzzle */
  unsigned int getNumberOfShapes(void) const { return shapes.size(); }
  /** get a shape */
  const voxel_c * getShape(unsigned int idx) const { bt_assert(idx < shapes.size()); return shapes[idx].get(); }
  /** get a shape */
  voxel_c * getShape(unsigned int idx) { bt_assert(idx < shapes.size()); return shapes[idx].get(); }
  /** get all shapes */
  const std::vector<std::unique_ptr<voxel_c>> & getShapes(void) const { return shapes; }
  /**
   * remove the num-th shape.
   * be careful this changes all ids and so all problems must be updated
   * changing them, removing solutions, result shapes or pieces in problems...
   */
  void removeShape(unsigned int idx);
  /**
   *  exchange 2 shapes in the list of shapes.
   *  this function takes care to update all the problems and solutions
   *  because they only index into the shape list and exchanging shapes requires
   *  updating those indices
   */
  void exchangeShapes(unsigned int s1, unsigned int s2);
  /**
   * Replace the shapes vector wholesale. Problems are NOT updated — the
   * caller is responsible for restoring a consistent problem snapshot
   * immediately after (used by puzzleHistory_c restore).
   */
  void adoptShapes(std::vector<std::unique_ptr<voxel_c>> newShapes);
  /**
   * Replace the colour palette wholesale. Each entry is packed R|G<<8|B<<16.
   * No shape or problem data is touched — caller must ensure consistency
   * (used by puzzleHistory_c restore alongside adoptShapes).
   */
  void adoptColors(std::vector<uint32_t> newColors);
  //@}


  /** \name  handle puzzle colours */
  //@{
  /** add a colour, return the index of the new colour */
  unsigned int addColor(unsigned char r, unsigned char g, unsigned char b);
  /**
   * remove the colour with the given colour id.
   *
   * `col` is a colour ID, running from 1 upwards, NOT an index into the
   * colour list the way addColor's return value and changeColor's and
   * getColor's `idx` are. This is the numbering shapes and problem_c's
   * colour constraints use, where id 0 is the neutral colour, so
   * `removeColor(n)` removes the colour `getColor(n-1)` reads. Id 0 names
   * no colour and cannot be removed.
   *
   * All shapes are updated to not use that
   * colour any more, colour constraints are updated for all problems to no
   * longer use that colour, its your task to make sure the now invalid solutions
   * are removed
   */
  void removeColor(unsigned int col);
  /** change the RGB value of one colour */
  void changeColor(unsigned int idx, unsigned char r, unsigned char g, unsigned char b);
  /** get the RGB value of one colour */
  void getColor(unsigned int idx, unsigned char * r, unsigned char * g, unsigned char * b) const;
  /** return the number of defined colours */
  unsigned int colorNumber(void) const { return colors.size(); }
  //@}


  /** \name handle problems */
  //@{
  /** add a new empty problem return its index */
  unsigned int addProblem(void);
  /** add a new problem as copy from another problem (from another puzzle).
   * A copy of the provided problem is created
   */
  unsigned int addProblem(const problem_c * prob);
  /** return the number of problems within this puzzle */
  unsigned int getNumberOfProblems(void) const { return problems.size(); }
  /** remove problem with the given index freeing all its resources */
  void removeProblem(unsigned int p);
  /** exchange problem at index p1 with problem at index p2 */
  void exchangeProblems(unsigned int p1, unsigned int p2);
  /** get the problem at index p */
  const problem_c * getProblem(unsigned int p) const { bt_assert(p < problems.size()); return problems[p].get(); }
  /** get the problem at index p */
  problem_c * getProblem(unsigned int p) { bt_assert(p < problems.size()); return problems[p].get(); }
  /** get all problems */
  const std::vector<std::unique_ptr<problem_c>> & getProblems(void) const { return problems; }
  //@}


  /** \name the puzzle comment functions */
  //@{
  /** set comment there is no limitation in size or characters.  */
  void setComment(const std::string & com) { comment = com; }
  /** get comment */
  const std::string & getComment(void) const { return comment; }
  /** find out if the comment popup flag is set */
  bool getCommentPopup(void) const { return commentPopup; }
  /** set or reset comment popup flag */
  void setCommentPopup(bool val) { commentPopup = val; }
  //@}

  /** \name the program that wrote the loaded file (v3 files name it) */
  //@{
  void setWriter(const std::string & name, const std::string & version, const std::string & url) {
    writerName = name;
    writerVersion = version;
    writerUrl = url;
  }
  const std::string & getWriterName(void) const { return writerName; }
  const std::string & getWriterVersion(void) const { return writerVersion; }
  const std::string & getWriterUrl(void) const { return writerUrl; }
  //@}

  /** \name the pieces' actual play and bevel */
  //@{
  /** the stored model, unset when the default applies */
  const std::optional<rotationGeometry::model_t> & getRotationModel(void) const { return rotationModel; }
  /** Store the model; throws when it is not a valid one (validRotationModel).
   *  Other pieces are an edit of every problem: their solutions become
   *  unknown, unless they were found without turns, and less play or a smaller bevel, which adds material, drops
   *  the disassemblies that turn (problem_c::piecesChanged). Storing the
   *  model that applies already (the default) changes nothing. */
  void setRotationModel(const rotationGeometry::model_t & model);
  /** back to the default model, an edit like setRotationModel */
  void clearRotationModel(void);
  /** how many disassemblies setRotationModel(model) drops: those that turn,
   *  when the model has less play or a smaller bevel than the one now */
  unsigned int droppedByRotationModel(const rotationGeometry::model_t & model) const;
  /** how many problems setRotationModel(model) resets the search of
   *  (problem_c::searchDependsOnRotationModel), when the model differs */
  unsigned int resetByRotationModel(const rotationGeometry::model_t & model) const;
  /** rotationGeometry::minPlay (0.001) <= play < 1 and 0 <= bevel < half the cube */
  static bool validRotationModel(const rotationGeometry::model_t & model);
  //@}

public:

private:

  using preloadedSolutions_t = std::map<std::pair<size_t, size_t>, std::vector<std::unique_ptr<solution_c>>>;

  /** internal helper used by streaming-chunked puzzle_c::load() */
  puzzle_c(const pugi::xml_node & node,
           std::unique_ptr<gridType_c> preloadedGt,
           preloadedSolutions_t * preloadedSolutions);

  /* save the puzzle as v2 using the given XML-writer */
  void saveV2(xmlWriter_c & xml) const;

  /* the children of <puzzle> (v1, v2) */
  void loadBody(const pugi::xml_node & body,
                std::unique_ptr<gridType_c> & preloadedGt,
                preloadedSolutions_t * preloadedSolutions);

  // no copying and assigning
  puzzle_c(const puzzle_c&) = delete;
  puzzle_c& operator=(const puzzle_c&) = delete;

};

/** Thrown by loading a file whose format version this BurrTools does not
 *  read: what() is a plain message for the user, naming the program that
 *  wrote the file and where to get a newer BurrTools; show it as it is. */
class newerFormatException_c : public xmlParserException_c
{
  public:
    explicit newerFormatException_c(const std::string & message)
      : xmlParserException_c(message, plain_t{}) {}
};

/** Compare the releases of two BurrTools versions ("0.9.0", and
 *  "v0.8.0-87-g5f2e8a9a-dirty" counts as 0.8.0: development builds are not
 *  ordered across branches): negative, 0 or positive as a is older, the
 *  same or newer; none when one does not parse. */
std::optional<int> compareBurrToolsVersions(const std::string & a, const std::string & b);

/** This program's version, as written into `<generator version>`: git
 *  describe's form without the leading "v" ("0.9.0", "0.8.0-87-g5f2e8a9a"). */
std::string burrToolsVersion(void);

/** When the loaded file was written by a newer BurrTools release than this
 *  one (development builds count as the release they are based on): a
 *  notice for the user naming that version and where to get it; else
 *  empty. Information only, the file was read completely. */
std::string newerVersionNotice(const puzzle_c & puzzle);

#endif
