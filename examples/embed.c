/* cc -std=c23 -Iinclude examples/embed.c build/libwrack.a -lm -o build/embed */
#include "wrack.h"
#include <string.h>

int main(void) {
    uint8_t bytes[] = "header:abcdefghij";
    wr_document document;
    wr_program recipe = {0};
    wr_report report;
    wr_error error = {0};
    bool ok = wr_document_init(&document, bytes, sizeof(bytes)-1,
                               (wr_guard){WR_OFFSET, 7}, &error)
        && wr_program_add(&recipe, "reverse", &error)
        && wr_apply(&document, &recipe, &report, &error);
    if (ok) printf("%.*s (%zu bytes changed)\n", (int)document.size, bytes, report.changed_bytes);
    else fprintf(stderr, "%s\n", error.message);
    wr_program_free(&recipe);
    return ok ? 0 : 1;
}
