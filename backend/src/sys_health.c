#include "daemon.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/utsname.h>
#include <unistd.h>

static int read_cpu_pct(unsigned long long *prev_total, unsigned long long *prev_idle) {
    FILE *f = fopen("/proc/stat", "r");
    if (!f) return 0;
    unsigned long long u = 0, n = 0, s = 0, idle = 0, iow = 0, irq = 0, sirq = 0, steal = 0;
    int scanned = fscanf(f, "cpu %llu %llu %llu %llu %llu %llu %llu %llu",
                         &u, &n, &s, &idle, &iow, &irq, &sirq, &steal);
    fclose(f);
    if (scanned < 4) return 0;

    unsigned long long total = u + n + s + idle + iow + irq + sirq + steal;
    unsigned long long idle_all = idle + iow;

    if (*prev_total == 0) {
        *prev_total = total;
        *prev_idle = idle_all;
        return 0;
    }

    unsigned long long dt = total - *prev_total;
    unsigned long long di = idle_all - *prev_idle;
    *prev_total = total;
    *prev_idle = idle_all;

    if (dt == 0) return 0;
    int pct = (int)(((dt - di) * 100ULL) / dt);
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;
    return pct;
}

static void read_mem_mb(int *used_mb, int *total_mb) {
    FILE *f = fopen("/proc/meminfo", "r");
    if (!f) return;
    char key[64];
    unsigned long val_kb = 0;
    unsigned long mem_total = 0, mem_avail = 0;
    while (fscanf(f, "%63s %lu kB\n", key, &val_kb) == 2) {
        if (strcmp(key, "MemTotal:") == 0) mem_total = val_kb;
        else if (strcmp(key, "MemAvailable:") == 0) mem_avail = val_kb;
    }
    fclose(f);
    if (mem_total > 0) {
        *total_mb = (int)(mem_total / 1024UL);
        *used_mb = (int)((mem_total > mem_avail ? mem_total - mem_avail : 0) / 1024UL);
    }
}

static double read_soc_temp_c(void) {
    FILE *f = fopen("/sys/class/thermal/thermal_zone0/temp", "r");
    if (!f) return 0.0;
    long milli = 0;
    if (fscanf(f, "%ld", &milli) != 1) {
        fclose(f);
        return 0.0;
    }
    fclose(f);
    return (double)milli / 1000.0;
}

static uint64_t read_uptime_sec(void) {
    FILE *f = fopen("/proc/uptime", "r");
    if (!f) return 0;
    double up = 0.0;
    if (fscanf(f, "%lf", &up) != 1) up = 0.0;
    fclose(f);
    return (uint64_t)up;
}

void *health_thread_main(void *arg) {
    AppState *app = (AppState *)arg;
    unsigned long long prev_total = 0, prev_idle = 0;

    char host[64] = "raspberrypi";
    gethostname(host, sizeof(host) - 1);

    struct utsname u;
    char kernel[64] = "Linux";
    if (uname(&u) == 0) {
        snprintf(kernel, sizeof(kernel), "%s %s %s", u.sysname, u.release, u.machine);
    }

    pthread_mutex_lock(&app->state_lock);
    str_copy(app->pi.hostname, sizeof(app->pi.hostname), host);
    str_copy(app->pi.daemon_name, sizeof(app->pi.daemon_name), "cellular_discovery_d");
    str_copy(app->pi.kernel, sizeof(app->pi.kernel), kernel);
    pthread_mutex_unlock(&app->state_lock);

    while (app->running) {
        int cpu = read_cpu_pct(&prev_total, &prev_idle);
        int ram_used = 0, ram_total = 0;
        read_mem_mb(&ram_used, &ram_total);
        double temp_c = read_soc_temp_c();
        uint64_t uptime = read_uptime_sec();

        double disk_used_gb = 0.0, disk_total_gb = 0.0;
        struct statvfs stv;
        if (statvfs("/", &stv) == 0) {
            double total_b = (double)stv.f_blocks * (double)stv.f_frsize;
            double free_b = (double)stv.f_bavail * (double)stv.f_frsize;
            disk_total_gb = total_b / (1024.0 * 1024.0 * 1024.0);
            disk_used_gb = (total_b - free_b) / (1024.0 * 1024.0 * 1024.0);
        }

        double db_mb = 0.0;
        struct stat st;
        if (stat(app->cfg.db_path, &st) == 0) {
            db_mb += (double)st.st_size / (1024.0 * 1024.0);
        }
        char wal_path[280];
        snprintf(wal_path, sizeof(wal_path), "%s-wal", app->cfg.db_path);
        if (stat(wal_path, &st) == 0) {
            db_mb += (double)st.st_size / (1024.0 * 1024.0);
        }

        pthread_mutex_lock(&app->state_lock);
        app->pi.cpu_load_pct = cpu;
        app->pi.ram_used_mb = ram_used;
        app->pi.ram_total_mb = ram_total;
        app->pi.disk_used_gb = disk_used_gb;
        app->pi.disk_total_gb = disk_total_gb;
        app->pi.sqlite_db_mb = db_mb;
        app->pi.soc_temp_c = temp_c;
        app->pi.uptime_sec = uptime;
        pthread_mutex_unlock(&app->state_lock);

        sleep(2);
    }

    return NULL;
}
