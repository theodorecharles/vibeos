// LibJS uses Unicode ID_Start and ID_Continue from LibUnicode, backed by
// ICU. Freeze the host ICU's range data at build time so no ICU executable
// or runtime dependencies enter the x86-64 parser.
#include <stdio.h>
#include <unicode/uchar.h>

static void emit(const char *name, UProperty property)
{
    printf("pub fn code_point_has_identifier_%s_property(c: u32) -> bool {\n"
           "    let ranges: &[(u32,u32)] = &[\n", name);
    for (int32_t i = 0; i <= 0x10ffff; ++i) {
        if (!u_hasBinaryProperty(i, property))
            continue;
        int32_t first = i;
        while (i < 0x10ffff && u_hasBinaryProperty(i + 1, property))
            ++i;
        printf("        (%d, %d),\n", first, i);
    }
    puts("    ];\n"
         "    let i = ranges.partition_point(|(_, last)| *last < c);\n"
         "    i < ranges.len() && ranges[i].0 <= c\n"
         "}");
}

int main(void)
{
    emit("start", UCHAR_ID_START);
    emit("continue", UCHAR_ID_CONTINUE);
    return ferror(stdout) || fflush(stdout) != 0;
}
