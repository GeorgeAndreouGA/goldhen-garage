// Prints what library_load() finds on a pretend console (TALLY_ROOT = folder): the facts, then one line per game.
// Used by tests/library_test.py, which builds app.db files shaped like the real console's.
//   usage: library_dump <fake console folder>
#include "library.h"
#include "timeutil.h"

#include <stdio.h>
#include <stdlib.h>

int main(int argc, char** argv)
{
    if (argc < 2) return 2;
    setenv("TALLY_ROOT", argv[1], 1);
    ConsoleFacts f;
    std::vector<Game> games = library_load(f);
    printf("db_ok=%d games=%d play=%d\n", f.db_ok ? 1 : 0, f.games, f.console_playtime ? 1 : 0);
    for (const std::string& t : f.tables) printf("table %s\n", t.c_str());
    for (const Game& g : games)
        printf("game\t%s\t%s\t%lld\t%lld\t%llu\t%d\t%d\t%d\n", g.id.c_str(), g.name.c_str(), (long long)g.last_access, (long long)g.installed_at, (unsigned long long)g.bytes, g.retail ? 1 : 0, g.present ? 1 : 0, g.app ? 1 : 0);
    return 0;
}
