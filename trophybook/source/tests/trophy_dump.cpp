// Prints what the trophy reader finds, one line per trophy, so a script can compare it with what sqlite3 says.
#include "../src/trophy.h"
#include "../src/platform.h"
#include "../src/timeutil.h"
#include <stdio.h>

int main()
{
    time_set_utc_offset(platform_utc_offset());
    auto users = trophy_list_users();
    for (auto& u : users) {
        std::string err;
        if (!trophy_load(u, err)) { printf("USER %08x %s ERROR %s\n", u.user_id, u.name.c_str(), err.c_str()); continue; }
        printf("USER %08x %s sets=%zu earned=%d/%d rarity=%d\n", u.user_id, u.name.c_str(), u.sets.size(), u.tot.got[0], u.tot.n[0], u.rarity_found);
        for (auto& s : u.sets) {
            printf("SET %s|%s|%zu groups|%d/%d|first=%lld last=%lld|trp=%d\n", s.npwr.c_str(), s.name.c_str(), s.groups.size(), s.tot.got[0], s.tot.n[0], (long long)s.first_when, (long long)s.last_when, s.trp.empty() ? 0 : 1);
            for (auto& t : s.t)
                printf("T %s|%d|%d|%d|%d|%d|%lld|%s|%s|%.1f\n", s.npwr.c_str(), t.id, t.group, t.grade, t.hidden, t.earned, (long long)t.when, t.name.c_str(), t.desc.c_str(), t.rate);
            const Img* i0 = trophy_picture(s, -1, 120);
            const Img* i1 = trophy_picture(s, 1, 100);
            int rows = 0;      // rows of the cover's square that the picture fills
            for (int y = 0; i0 && y < i0->h; y++)
                rows += (i0->px[(size_t)y * i0->w + i0->w / 2] >> 24) > 0;
            printf("PIC %s cover=%d first=%d rows=%d\n", s.npwr.c_str(), i0 ? i0->w : 0, i1 ? i1->w : 0, rows);
        }
    }
    return 0;
}
