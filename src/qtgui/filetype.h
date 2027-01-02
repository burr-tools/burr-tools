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
#ifndef BTQT_FILETYPE_H
#define BTQT_FILETYPE_H

#include <QString>

/* Puzzle files (.xmpuzzle) in the system's file manager: opened by this
 * program, with BurrTools's document icon. BurrTools has no installer to set
 * that up, so Settings does (SettingsController::openPuzzleFiles), for this
 * user only and only when asked:
 *
 *  - Windows: the file type BurrTools.Puzzle in the registry;
 *  - Linux and the BSDs: a desktop entry, the MIME type and the icons in
 *    ~/.local/share, which also puts BurrTools into the desktop's menu;
 *  - macOS: nothing, the app bundle declares it (scripts/make-macos-app.sh).
 */
namespace filetype {

  /* Where to register, and what. Tests bring their own. */
  struct Place {
    QString root;      ///< Windows: the key below HKEY_CURRENT_USER; else the data directory
    QString program;   ///< the program that opens the files, its full path
    bool live = false; ///< the user's real one: the desktop is told of a change
    QString choice;    ///< Windows: the key that holds the user's own choice of program
  };

  bool supported(void);

  /* the user's own, and this program (an AppImage: the image itself) */
  Place standard(void);

  /* whether `place.program` is the one registered; another copy's
   * registration is not */
  bool registered(const Place & place);

  /* Windows: the user has chosen another program for these files (Open with),
   * which comes before what programs register, and which only they can
   * change. Never elsewhere: there add() makes the choice. */
  bool overruled(const Place & place);

  /* Windows: where the user chose this program by hand (Open with, then the
   * program's file), Windows makes a type of its own with neither name nor
   * icon: large icons are then the program's, small ones a blank window. This
   * gives that type our name and the document icon. Nothing elsewhere, or when
   * the user chose another program. */
  void describeChosen(const Place & place);

  /* false when it could not be done, in part or at all */
  bool add(const Place & place);

  /* takes back what add() did; another copy's registration stays */
  bool remove(const Place & place);

  /* the desktop entry's Exec line for a program (Linux), quoted as the
   * Desktop Entry Specification asks */
  QString execLine(const QString & program);
}

#endif
