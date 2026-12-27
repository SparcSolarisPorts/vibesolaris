/* SPDX-License-Identifier: Unlicense */
/* Security Review Tool - Code vulnerability scanning */
#include "vibesolaris.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>

typedef enum {
    VS_SEC_CRITICAL,
    VS_SEC_HIGH,
    VS_SEC_MEDIUM,
    VS_SEC_LOW,
    VS_SEC_INFO
} VSSecSeverity;

typedef struct {
    const char *pattern;
    const char *description;
    const char *category;
    VSSecSeverity severity;
    const char *recommendation;
} VSSecRule;

/* Security vulnerability patterns */
static const VSSecRule security_rules[] = {
    /* Injection vulnerabilities */
    {"system(", "Command injection risk", "Injection", VS_SEC_CRITICAL,
     "Use exec() with array arguments or sanitize input"},
    {"popen(", "Command injection risk", "Injection", VS_SEC_CRITICAL,
     "Use safer alternatives or validate input"},
    {"eval(", "Code injection risk", "Injection", VS_SEC_CRITICAL,
     "Avoid eval() with user input"},
    {"exec(", "Command execution", "Injection", VS_SEC_HIGH,
     "Validate and sanitize all inputs"},
    {"shell_exec(", "Command injection risk", "Injection", VS_SEC_CRITICAL,
     "Use parameterized commands"},

    /* SQL injection */
    {"SELECT", "Potential SQL injection", "Injection", VS_SEC_HIGH,
     "Use parameterized queries or prepared statements"},
    {"INSERT INTO", "Potential SQL injection", "Injection", VS_SEC_HIGH,
     "Use parameterized queries"},
    {"UPDATE", "Potential SQL injection", "Injection", VS_SEC_HIGH,
     "Use parameterized queries"},
    {"DELETE FROM", "Potential SQL injection", "Injection", VS_SEC_HIGH,
     "Use parameterized queries"},

    /* Buffer overflows */
    {"strcpy(", "Buffer overflow risk", "Memory", VS_SEC_HIGH,
     "Use strncpy() with size limit"},
    {"strcat(", "Buffer overflow risk", "Memory", VS_SEC_HIGH,
     "Use strncat() with size limit"},
    {"gets(", "Buffer overflow risk", "Memory", VS_SEC_CRITICAL,
     "Use fgets() instead"},
    {"sprintf(", "Buffer overflow risk", "Memory", VS_SEC_HIGH,
     "Use snprintf() with size limit"},
    {"scanf(\"%s", "Buffer overflow risk", "Memory", VS_SEC_HIGH,
     "Use width limit in format string"},

    /* Crypto issues */
    {"MD5", "Weak hash algorithm", "Cryptography", VS_SEC_MEDIUM,
     "Use SHA-256 or better"},
    {"SHA1", "Weak hash algorithm", "Cryptography", VS_SEC_MEDIUM,
     "Use SHA-256 or better"},
    {"DES", "Weak encryption", "Cryptography", VS_SEC_HIGH,
     "Use AES-256 or modern encryption"},
    {"RC4", "Weak encryption", "Cryptography", VS_SEC_HIGH,
     "Use AES-256 or modern encryption"},

    /* Authentication */
    {"password", "Hardcoded credential", "Authentication", VS_SEC_CRITICAL,
     "Use environment variables or secure storage"},
    {"api_key", "Hardcoded credential", "Authentication", VS_SEC_CRITICAL,
     "Use environment variables or secure storage"},
    {"secret", "Hardcoded credential", "Authentication", VS_SEC_CRITICAL,
     "Use environment variables or secure storage"},
    {"token", "Hardcoded credential", "Authentication", VS_SEC_HIGH,
     "Use secure token storage"},

    /* File operations */
    {"chmod(", "Permission modification", "File Access", VS_SEC_MEDIUM,
     "Review permission settings"},
    {"chown(", "Ownership modification", "File Access", VS_SEC_MEDIUM,
     "Review ownership changes"},
    {"unlink(", "File deletion", "File Access", VS_SEC_MEDIUM,
     "Validate path before deletion"},
    {"rmdir(", "Directory deletion", "File Access", VS_SEC_MEDIUM,
     "Validate path before deletion"},

    /* Network */
    {"socket(", "Network socket", "Network", VS_SEC_INFO,
     "Ensure proper error handling and validation"},
    {"connect(", "Network connection", "Network", VS_SEC_INFO,
     "Validate remote address"},
    {"bind(", "Network binding", "Network", VS_SEC_MEDIUM,
     "Restrict binding address"},

    /* Path traversal */
    {"../", "Path traversal risk", "File Access", VS_SEC_HIGH,
     "Validate and sanitize file paths"},
    {"..\\", "Path traversal risk", "File Access", VS_SEC_HIGH,
     "Validate and sanitize file paths"},

    /* Race conditions */
    {"access(", "TOCTOU race condition", "Race Condition", VS_SEC_MEDIUM,
     "Use open() with O_CREAT|O_EXCL instead"},
    {"stat(", "Potential TOCTOU", "Race Condition", VS_SEC_LOW,
     "Review usage for race conditions"},

    /* Null pointer */
    {"NULL", "Potential null pointer", "Memory", VS_SEC_LOW,
     "Add null checks before dereference"},
};

#define SEC_RULE_COUNT (sizeof(security_rules) / sizeof(security_rules[0]))

typedef struct {
    char file[VS_MAX_PATH];
    int line;
    VSSecSeverity severity;
    char category[64];
    char description[256];
    char recommendation[256];
    char code_snippet[512];
} VSSecFinding;

typedef struct {
    VSSecFinding *findings;
    int count;
    int capacity;
    int critical_count;
    int high_count;
    int medium_count;
    int low_count;
    int info_count;
} VSSecReport;

static const char *severity_name(VSSecSeverity sev) {
    switch (sev) {
        case VS_SEC_CRITICAL: return "CRITICAL";
        case VS_SEC_HIGH: return "HIGH";
        case VS_SEC_MEDIUM: return "MEDIUM";
        case VS_SEC_LOW: return "LOW";
        case VS_SEC_INFO: return "INFO";
        default: return "UNKNOWN";
    }
}

static void add_finding(VSSecReport *report, const char *file, int line,
                       const VSSecRule *rule, const char *snippet) {
    if (report->count >= report->capacity) {
        report->capacity = report->capacity ? report->capacity * 2 : 32;
        report->findings = realloc(report->findings,
                                  report->capacity * sizeof(VSSecFinding));
    }

    VSSecFinding *f = &report->findings[report->count++];
    strncpy(f->file, file, sizeof(f->file) - 1);
    f->file[sizeof(f->file) - 1] = 0;
    f->line = line;
    f->severity = rule->severity;
    strncpy(f->category, rule->category, sizeof(f->category) - 1);
    f->category[sizeof(f->category) - 1] = 0;
    strncpy(f->description, rule->description, sizeof(f->description) - 1);
    f->description[sizeof(f->description) - 1] = 0;
    strncpy(f->recommendation, rule->recommendation, sizeof(f->recommendation) - 1);
    f->recommendation[sizeof(f->recommendation) - 1] = 0;
    strncpy(f->code_snippet, snippet, sizeof(f->code_snippet) - 1);
    f->code_snippet[sizeof(f->code_snippet) - 1] = 0;

    /* Update severity counts */
    switch (rule->severity) {
        case VS_SEC_CRITICAL: report->critical_count++; break;
        case VS_SEC_HIGH: report->high_count++; break;
        case VS_SEC_MEDIUM: report->medium_count++; break;
        case VS_SEC_LOW: report->low_count++; break;
        case VS_SEC_INFO: report->info_count++; break;
    }
}

static void scan_file(const char *path, VSSecReport *report) {
    FILE *f = fopen(path, "r");
    if (!f) return;

    char line[2048];
    int line_num = 0;

    while (fgets(line, sizeof(line), f)) {
        line_num++;

        /* Check against all rules */
        for (size_t i = 0; i < SEC_RULE_COUNT; i++) {
            if (strstr(line, security_rules[i].pattern)) {
                /* Strip newline for snippet */
                char snippet[512];
                strncpy(snippet, line, sizeof(snippet) - 1);
                snippet[sizeof(snippet) - 1] = 0;
                char *nl = strchr(snippet, '\n');
                if (nl) *nl = 0;

                add_finding(report, path, line_num, &security_rules[i], snippet);
            }
        }
    }

    fclose(f);
}

static int should_scan_file(const char *name) {
    const char *ext = strrchr(name, '.');
    if (!ext) return 0;

    /* Supported source file extensions */
    return strcmp(ext, ".c") == 0 ||
           strcmp(ext, ".cpp") == 0 ||
           strcmp(ext, ".cc") == 0 ||
           strcmp(ext, ".cxx") == 0 ||
           strcmp(ext, ".h") == 0 ||
           strcmp(ext, ".hpp") == 0 ||
           strcmp(ext, ".py") == 0 ||
           strcmp(ext, ".js") == 0 ||
           strcmp(ext, ".ts") == 0 ||
           strcmp(ext, ".java") == 0 ||
           strcmp(ext, ".php") == 0 ||
           strcmp(ext, ".go") == 0 ||
           strcmp(ext, ".rs") == 0 ||
           strcmp(ext, ".rb") == 0 ||
           strcmp(ext, ".sh") == 0 ||
           strcmp(ext, ".bash") == 0;
}

static void scan_directory(const char *path, VSSecReport *report, int recursive) {
    DIR *d = opendir(path);
    if (!d) return;

    struct dirent *e;
    while ((e = readdir(d))) {
        if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0) {
            continue;
        }

        /* Skip hidden files and common build directories */
        if (e->d_name[0] == '.' ||
            strcmp(e->d_name, "node_modules") == 0 ||
            strcmp(e->d_name, "build") == 0 ||
            strcmp(e->d_name, "dist") == 0 ||
            strcmp(e->d_name, "target") == 0) {
            continue;
        }

        char full_path[VS_MAX_PATH];
        snprintf(full_path, sizeof(full_path), "%s/%s", path, e->d_name);

        struct stat st;
        if (stat(full_path, &st) == 0) {
            if (S_ISDIR(st.st_mode) && recursive) {
                scan_directory(full_path, report, recursive);
            } else if (S_ISREG(st.st_mode) && should_scan_file(e->d_name)) {
                scan_file(full_path, report);
            }
        }
    }

    closedir(d);
}

char *vs_security_review(const char *path, const char *scope) {
    VSSecReport report = {0};

    int recursive = 1;
    if (scope && strcmp(scope, "file") == 0) {
        recursive = 0;
    }

    struct stat st;
    if (stat(path, &st) == 0) {
        if (S_ISDIR(st.st_mode)) {
            scan_directory(path, &report, recursive);
        } else if (S_ISREG(st.st_mode)) {
            scan_file(path, &report);
        }
    } else {
        char *err = malloc(256);
        snprintf(err, 256, "Error: Path not found: %s", path);
        return err;
    }

    /* Generate report */
    size_t cap = 64 * 1024;
    char *out = malloc(cap);
    size_t pos = 0;

    pos += snprintf(out + pos, cap - pos,
                   "Security Review Report\n"
                   "======================\n\n");

    pos += snprintf(out + pos, cap - pos,
                   "Path: %s\n"
                   "Scope: %s\n"
                   "Total Findings: %d\n\n",
                   path, scope ? scope : "recursive", report.count);

    pos += snprintf(out + pos, cap - pos,
                   "Severity Breakdown:\n"
                   "  CRITICAL: %d\n"
                   "  HIGH:     %d\n"
                   "  MEDIUM:   %d\n"
                   "  LOW:      %d\n"
                   "  INFO:     %d\n\n",
                   report.critical_count, report.high_count,
                   report.medium_count, report.low_count, report.info_count);

    if (report.count > 0) {
        pos += snprintf(out + pos, cap - pos, "Findings:\n\n");

        for (int i = 0; i < report.count && pos < cap - 1024; i++) {
            VSSecFinding *f = &report.findings[i];
            pos += snprintf(out + pos, cap - pos,
                           "[%s] %s:%d\n"
                           "Category: %s\n"
                           "Issue: %s\n"
                           "Code: %s\n"
                           "Recommendation: %s\n\n",
                           severity_name(f->severity), f->file, f->line,
                           f->category, f->description,
                           f->code_snippet, f->recommendation);
        }
    } else {
        pos += snprintf(out + pos, cap - pos,
                       "No security issues found.\n");
    }

    free(report.findings);
    return out;
}
