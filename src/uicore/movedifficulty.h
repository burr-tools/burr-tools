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
#ifndef BTUI_MOVEDIFFICULTY_H
#define BTUI_MOVEDIFFICULTY_H

#include "../lib/solution.h"

#include <atomic>
#include <chrono>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <vector>

/* How hard an assembly is to take apart, for the Movements explorer's Rate
 * (design/2026-12-22-movements-difficulty.md): the moves of someone who sees
 * every possible move and leans towards the right one, but does not know
 * which it is. After Jarušek and Pelánek's model of people at Sokoban, but
 * that the move just made is not taken back while there is another.
 */
namespace btui {

  class MovementTree;

  /* States and the choices at each, packed: a stage has tens of thousands
   * of states and some dozens of choices at each. A choice leads to one or
   * more states -- a slide of the same pieces the same way is one choice,
   * however far -- or out of the stage (kOut). */
  struct MoveGraph {
    static constexpr int kOut = -1;
    std::vector<int> to;                       ///< the choices' states, one choice after the other
    std::vector<int> choiceEnd{ 0 };           ///< choice c leads to to[choiceEnd[c]] .. to[choiceEnd[c + 1] - 1]
    std::vector<int> stateEnd{ 0 };            ///< state s has the choices stateEnd[s] .. stateEnd[s + 1] - 1
    int states(void) const { return int(stateEnd.size()) - 1; }
    /* the next state's choices. They may lead to states added later, or
     * never: a choice that leads only to those is not counted */
    void addState(const std::vector<std::vector<int>> & choices);
  };

  struct MoveWalk {
    int moves = 0;                             ///< the shortest way
    double expected = 0;                       ///< the moves of who has to find it
    double choices = 0;                        ///< to choose from at a step of the shortest way, on average
    std::vector<int> way;                      ///< its states, the first one's to the one it goes out from
  };

  /* From state 0 out of the graph, or to the state `goal`. Nothing when that
   * cannot be reached, or `stop` said so meanwhile. No random numbers: the
   * same graph gives the same value. */
  std::optional<MoveWalk> walkGraph(const MoveGraph & g, int goal = MoveGraph::kOut,
                                    const std::function<bool()> & stop = {});
  /* the state the most moves from state 0; 0 when nothing moves */
  int farthestState(const MoveGraph & g);

  /* The rating of one assembly. A stage runs from one state to the next
   * piece or group out, along the stored disassembly where there is one,
   * else to the nearest removal; after a split both parts count. Each stage
   * is searched from the stored way outwards, in passes over all of them:
   * kFirstPass states each, then kPass more at a time, until every state is
   * known, another pass changed nothing to speak of, or the time is over.
   * The time cuts only the search: a rating is had even from none.
   *
   * run() may run on a worker thread, once; the tree is its own. halt() and
   * positions() from any thread. */
  class MoveDifficulty {
  public:
    static constexpr int kFirstPass = 1000;
    static constexpr int kPass = 10000;
    static constexpr std::chrono::milliseconds kLimit{ 20000 };

    /* `tree`: a fresh one of the assembly and its stored disassembly */
    explicit MoveDifficulty(std::unique_ptr<MovementTree> tree);
    ~MoveDifficulty(void);

    enum class Halt { No, Finish, Drop };
    /* Finish: the time is over, rate by what is known. Drop: no rating. A
     * planner run under way (turns) is its rotation context's to cut short;
     * what it found meanwhile is not used. */
    void halt(Halt h) { m_halt = h; }
    int positions(void) const { return m_positions; }

    /* nothing after halt(Drop) */
    std::optional<solutionDifficulty_t> run(std::chrono::milliseconds limit = kLimit);

  private:
    struct Stage;
    bool halted(void);
    bool dropped(void) const { return m_halt == Halt::Drop; }
    void open(Stage & s);
    bool search(void);
    void grow(Stage & s, int states);
    void rate(Stage & s);
    void findNext(Stage & s, const std::vector<int> & way);

    std::unique_ptr<MovementTree> m_tree;
    std::vector<int> m_path;                          ///< the stored disassembly's nodes, by step
    bool m_wholePath = false;                         ///< the tree follows it to its end
    std::map<int, std::unique_ptr<Stage>> m_stages;   ///< by the node it starts from
    std::chrono::steady_clock::time_point m_end;
    std::atomic<Halt> m_halt{ Halt::No };
    std::atomic<int> m_positions{ 0 };
  };

  /* "feels like" is worth saying: more than a tenth above the moves */
  bool feelsHarder(const solutionDifficulty_t & d);
  bool feelsHarder(const solutionDifficulty_t::stage_t & s);
}

#endif
