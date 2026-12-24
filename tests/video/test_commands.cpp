// SPDX-License-Identifier: GPL-2.0-or-later
// The pieces of a DkCmdBuf are used again after each frame. The library here is a small one that does what deko3d 0.5.0
// does with them; the true one is in switch/test_gpu.c
#include <cstdio>
#include <vector>
#include "commands.h"

static unsigned wrong;
static void check(const char* what, bool good) { if (!good) printf("blocos de comandos: %s\n", what), ++wrong; }

struct Library {
    CommandPieces pieces{};
    std::vector<CommandPiece*> made;
    void Take(size_t size) { // the first free one where it fits, or a new one
        CommandPiece** from = &pieces.free;
        while (*from && (*from)->size < size) from = &(*from)->next;
        CommandPiece* piece = *from;
        if (piece) *from = piece->next;
        else made.push_back(piece = new CommandPiece{nullptr, size < 1008 ? 1008 : size});
        piece->next = pieces.used;
        pieces.used = piece;
    }
    void Clear() {
        if (!pieces.used) return;
        pieces.used->next = pieces.free;
        pieces.free = pieces.used;
        pieces.used = nullptr;
    }
    size_t Free() const { size_t count = 0; for (const CommandPiece* p = pieces.free; p && count <= made.size(); p = p->next) ++count; return count; }
    ~Library() { for (CommandPiece* piece : made) delete piece; }
};

int main() {
    for (const bool corrected : {false, true}) {
        Library library;
        size_t most = 0;
        bool all_free = true;
        for (int frame = 0; frame < 200; ++frame) {
            const size_t pieces = size_t(frame * 7 % 20); // also none, and one
            for (size_t i = 0; i < pieces; ++i) library.Take(i % 5 == 4 ? 3000 : 100);
            if (pieces > most) most = pieces;
            if (corrected) command_pieces_free(&library.pieces);
            library.Clear();
            all_free &= library.Free() == library.made.size();
        }
        if (corrected) check("um ficou de fora", all_free), check("foram pedidos mais do que um quadro usa", library.made.size() <= 2 * most);
        else check("a biblioteca do teste não perde nenhum, e devia", !all_free && library.made.size() > 1000);
    }
    if (!wrong) puts("blocos de comandos: 200 quadros usam sempre os mesmos");
    return wrong != 0;
}
