/* One preemptible, unprivileged document worker. Desktop applications do
   their device I/O in the kernel. The worker receives only a private copy. */
extern const u8 job_program[], job_program_end[], job_wordcount[], job_loop[], job_bad_instruction[], job_bounds[];
extern void job_enter(void), job_timer_entry(void), job_complete_entry(void);
extern const u32 job_exception_table[32];

enum JobState { JOB_EMPTY, JOB_RUNNING, JOB_DONE, JOB_FAILED, JOB_CANCELLED };
static enum JobState job_state;
static int job_supported;
static u32 job_slices, job_size, job_words, job_lines, job_next, job_vector, job_error, job_ip;
static int job_bad_result;
static char job_name[128], job_message[160];
/* Register order matches PUSHAD, followed by EIP, EFLAGS and the private ESP. */
u32 job_context[11];
#define JOB_PAGE 4096u
static u8 job_area[FS_FILE_MAX + JOB_PAGE] __attribute__((aligned(4096)));
static u8 job_trap_stack[16384] __attribute__((aligned(16)));
static u32 job_tss[26] __attribute__((aligned(16)));
static unsigned long long job_gdt[6] __attribute__((aligned(8)));
u32 job_directory[1024] __attribute__((aligned(4096)));
static u32 job_page_tables[3][1024] __attribute__((aligned(4096)));

static unsigned long long job_descriptor(u32 base, u32 limit, u8 access, u8 flags)
{
    return (limit & 0xffffu) | ((unsigned long long)(base & 0xffffffu) << 16) |
           ((unsigned long long)access << 40) | ((unsigned long long)(limit >> 16 & 15) << 48) |
           ((unsigned long long)flags << 52) | ((unsigned long long)(base >> 24) << 56);
}

static void job_set_gate(int n, u32 address, u8 flags)
{
    idt[n] = (struct IdtGate){address & 0xffff, 8, 0, flags, address >> 16};
}

static void job_install(void)
{
    u32 cr0, cr4;
    __asm__ volatile("mov %%cr0,%0" : "=r"(cr0));
    __asm__ volatile("mov %%cr4,%0" : "=r"(cr4));
    if ((cr0 & 0x80000000u) || (cr4 & 0x20) ||
        (u32)job_program % JOB_PAGE || job_program_end - job_program > (int)JOB_PAGE) return;
    /* Kernel image and ring-0 trap stack are below 8 MiB. The loader's
       normal stack is in 28-32 MiB. Identity-map just those regions while
       entering/leaving a task. Every unrelated page remains supervisor-only. */
    const unsigned regions[] = {0, 1, 7};
    for (int i = 0; i < 3; i++) {
        unsigned region = regions[i];
        job_directory[region] = (u32)job_page_tables[i] | (region < 2 ? 7 : 3);
        for (unsigned j = 0; j < 1024; j++) {
            u32 address = (region << 22) | (j << 12);
            u32 flags = 3;
            if (address == (u32)job_program) flags = 5; /* user code, read-only */
            if (address >= (u32)job_area && address < (u32)job_area + sizeof(job_area)) flags = 7;
            job_page_tables[i][j] = address | flags;
        }
    }
    job_gdt[1] = 0x00cf9a000000ffffull;
    job_gdt[2] = 0x00cf92000000ffffull;
    job_gdt[3] = job_descriptor((u32)job_program, job_program_end - job_program - 1, 0xf8, 4);
    job_gdt[4] = job_descriptor((u32)job_area, sizeof(job_area) - 1, 0xf2, 4);
    job_tss[1] = (u32)job_trap_stack + sizeof(job_trap_stack);
    job_tss[2] = 16;
    job_tss[25] = sizeof(job_tss) << 16; /* no I/O permission bitmap */
    job_gdt[5] = job_descriptor((u32)job_tss, sizeof(job_tss) - 1, 0x89, 0);
    struct IdtPointer gdt_ptr = {sizeof(job_gdt) - 1, (u32)job_gdt};
    __asm__ volatile("lgdt %0" : : "m"(gdt_ptr) : "memory");
    __asm__ volatile("ltr %0" : : "r"((u16)0x28) : "memory");
    for (int i = 0; i < 32; i++) job_set_gate(i, job_exception_table[i], 0x8e);
    job_set_gate(32, (u32)job_timer_entry, 0x8e);
    job_set_gate(0x80, (u32)job_complete_entry, 0xee);
    job_supported = 1;
}

void job_capture(const u32 *frame, int complete)
{
    for (int i = 0; i < 8; i++) job_context[i] = frame[i];
    job_context[8] = frame[8];
    job_context[9] = (frame[10] & 0xcd5u) | 0x202;
    job_context[10] = frame[11];
    if (complete) {
        if (frame[7] != 1 || frame[6] || frame[0] > job_size || frame[5] > job_size) {
            job_bad_result = 1;
            job_state = JOB_FAILED;
        } else {
            job_words = frame[0];
            job_lines = frame[5];
            job_state = JOB_DONE;
        }
    }
}

void job_fault(u32 vector, u32 error, u32 ip)
{
    job_vector = vector; job_error = error; job_ip = ip;
    job_state = JOB_FAILED;
}

static int job_start(int node, const char *diagnostic)
{
    if (!job_supported) { term_println("Protected jobs unavailable in this boot."); return 0; }
    if (job_state == JOB_RUNNING) { term_println("A job is running. Cancel it in System > Jobs."); return 0; }
    const u8 *entry = job_wordcount;
    job_size = 0;
    if (!diagnostic) {
        if (!fs_is_file(node) || !fs_read_node(node, job_area, FS_FILE_MAX, &job_size)) {
            term_println("Cannot read document."); return 0;
        }
        fs_path_for_node(node, job_name, sizeof(job_name));
    } else {
        if (str_eq_ci(diagnostic, "fault")) entry = job_bad_instruction;
        else if (str_eq_ci(diagnostic, "bounds")) entry = job_bounds;
        else if (str_eq_ci(diagnostic, "loop")) entry = job_loop;
        else { term_println("Usage: jobcheck fault | bounds | loop"); return 0; }
        str_copy(job_name, "Diagnostic: ", sizeof(job_name));
        append_str(job_name, sizeof(job_name), diagnostic);
    }
    /* Wipe the unused part so a new task cannot read the previous document. */
    k_memset(job_area + job_size, 0, sizeof(job_area) - job_size);
    k_memset(job_context, 0, sizeof(job_context));
    job_context[6] = job_size;
    job_context[8] = entry - job_program;
    job_context[9] = 0x202;
    job_context[10] = sizeof(job_area) - 16;
    job_ip = job_error = job_vector = job_slices = job_bad_result = 0;
    job_words = job_lines = 0;
    job_next = platform_ticks_ms();
    job_state = JOB_RUNNING;
    str_copy(job_message, "Running", sizeof(job_message));
    term_println("Job started. System > Jobs shows progress.");
    return 1;
}

static void job_cancel(void)
{
    if (job_state != JOB_RUNNING) return;
    job_state = JOB_CANCELLED;
    str_copy(job_message, "Job cancelled", sizeof(job_message));
    term_println(job_message);
    activity_note(job_message);
}

static int job_poll(void)
{
    if (job_state != JOB_RUNNING || (int)(platform_ticks_ms() - job_next) < 0) return 0;
    job_next = platform_ticks_ms() + 4;
    job_slices++;
    job_enter();
    if (job_state == JOB_RUNNING) return job_slices % 125 == 0;
    if (job_state == JOB_DONE) {
        str_copy(job_message, "Document stats: ", sizeof(job_message));
        append_u32(job_message, sizeof(job_message), job_size); append_str(job_message, sizeof(job_message), job_size == 1 ? " byte, " : " bytes, ");
        append_u32(job_message, sizeof(job_message), job_words); append_str(job_message, sizeof(job_message), job_words == 1 ? " word, " : " words, ");
        append_u32(job_message, sizeof(job_message), job_lines); append_str(job_message, sizeof(job_message), job_lines == 1 ? " newline" : " newlines");
    } else if (job_bad_result) str_copy(job_message, "Job stopped: invalid completion request", sizeof(job_message));
    else {
        str_copy(job_message, "Job stopped: ", sizeof(job_message));
        append_str(job_message, sizeof(job_message), job_vector == 6 ? "invalid instruction" :
                   job_vector == 13 || job_vector == 14 ? "access denied" : "processor exception");
        append_str(job_message, sizeof(job_message), " (vector "); append_u32(job_message, sizeof(job_message), job_vector);
        append_str(job_message, sizeof(job_message), ", offset "); append_u32(job_message, sizeof(job_message), job_ip);
        append_str(job_message, sizeof(job_message), ", error "); append_u32(job_message, sizeof(job_message), job_error);
        append_str(job_message, sizeof(job_message), ")");
    }
    term_println(job_message);
    activity_note(job_message);
    if (job_state == JOB_FAILED) {
        char report[384] = "Task: ";
        append_str(report, sizeof(report), job_name); append_str(report, sizeof(report), "\n");
        append_str(report, sizeof(report), job_message); append_str(report, sizeof(report), "\nCPU dispatches: ");
        append_u32(report, sizeof(report), job_slices); append_str(report, sizeof(report), "\n");
        if (fs_write_file("/etc/last-job-fault.txt", (const u8 *)report, k_strlen(report)))
            activity_note("Fault details saved in /etc/last-job-fault.txt");
        else activity_note("Fault report could not be saved. Copy the System report.");
    }
    return 1;
}
