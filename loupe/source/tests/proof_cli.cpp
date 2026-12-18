// Runs the file proof on the files named on the command line and prints every check. Used by tests/pkg_test.py.
#include "pkgcheck.h"
#include "platform.h"

#include <stdio.h>
#include <string.h>

int main(int argc, char** argv)
{
    Depth depth = D_PROOF;
    int rc = 0;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--look")) { depth = D_LOOK; continue; }
        FileProof p;
        ProofCtl ctl;
        proof_file(argv[i], depth, ctl, p, false);
        printf("FILE %s\nVERDICT %s\n", argv[i], p.verdict == V_SOUND ? "sound" : p.verdict == V_FLAW ? "flaw" : p.verdict == V_UNSURE ? "unsure" : "none");
        for (const Check& c : p.checks) printf("CHECK %s|%s|%s\n", c.v == V_SOUND ? "ok" : c.v == V_FLAW ? "FLAW" : "unsure", c.name.c_str(), c.detail.c_str());
        printf("HEADLINE %s\n", p.headline.c_str());
        if (p.is_pkg) printf("PKG %s|%s|%s|%s|%s|0x%08x\n", p.pkg.content_id.c_str(), p.pkg.title.c_str(), p.pkg.title_id.c_str(), p.pkg.category.c_str(), p.pkg.app_ver.c_str(), p.pkg.sys_ver);
        if (!p.pfs_hex.empty()) printf("PFS %s\n", p.pfs_hex.c_str());
        printf("READ %llu in %.3fs\n", (unsigned long long)p.bytes_read, p.seconds);
        if (p.verdict == V_FLAW) rc = 1;
    }
    return rc;
}
