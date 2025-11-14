#define _GNU_SOURCE
#include <unistd.h>
#include <sys/mman.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <fcntl.h>
#include <semaphore.h>
#include <string.h>
#include <time.h>

#define SHM_SIZE 4096
#define BUFFER_SIZE 1024

typedef struct {
    char data[BUFFER_SIZE];
    size_t length;
    int has_data;
    int terminate;
} shared_data_t;

static void xwrite(int fd, const char *buf, size_t len) {
    size_t off = 0;
    while (off < len) {
        ssize_t w = write(fd, buf + off, len - off);
        if (w <= 0) return;
        off += (size_t)w;
    }
}

static void generate_unique_name(const char *prefix, char *result, int index) {
    pid_t pid = getpid();
    static int counter = 0;
    int unique_id = pid + index + counter++;
    
    char num_str[32];
    char *num_p = num_str;
    int tmp = unique_id;
    
    if (tmp == 0) {
        *num_p++ = '0';
    } else {
        char rev_str[32];
        char *rev_p = rev_str;
        while (tmp > 0) {
            *rev_p++ = '0' + (tmp % 10);
            tmp /= 10;
        }
        rev_p--;
        while (rev_p >= rev_str) {
            *num_p++ = *rev_p--;
        }
    }
    *num_p = '\0';
    
    char *p = result;
    const char *pref = prefix;
    while (*pref) *p++ = *pref++;
    *p++ = '_';
    
    char *num_str_p = num_str;
    while (*num_str_p) *p++ = *num_str_p++;
    *p = '\0';
}

static int process_buffer(char *buffer, ssize_t bytes_read, shared_data_t *shm1, shared_data_t *shm2, 
                         sem_t *sem1, sem_t *sem2) {
    char *start = buffer;
    char *end = buffer;
    int found_empty_line = 0;
    
    while (end < buffer + bytes_read) {
        while (end < buffer + bytes_read && *end != '\n') {
            end++;
        }
        
        size_t line_length;
        if (end < buffer + bytes_read && *end == '\n') {
            line_length = end - start + 1;
        } else {
            line_length = end - start;
        }
        
        if (line_length == 1 && *start == '\n') {
            found_empty_line = 1;
            break;
        }
        
        size_t str_len_for_filter = line_length;
        if (line_length > 0 && *(start + line_length - 1) == '\n') {
            str_len_for_filter--;
        }
        
        shared_data_t *target_shm;
        sem_t *target_sem;
        
        if (str_len_for_filter > 10) {
            target_shm = shm2;
            target_sem = sem2;
        } else {
            target_shm = shm1;
            target_sem = sem1;
        }
        
        if (sem_wait(target_sem) == -1) {
            xwrite(STDERR_FILENO, "Error: sem_wait failed\n", 23);
            return found_empty_line;
        }
        
        memcpy(target_shm->data, start, line_length);
        target_shm->length = line_length;
        target_shm->has_data = 1;
        
        if (sem_post(target_sem) == -1) {
            xwrite(STDERR_FILENO, "Error: sem_post failed\n", 23);
            return found_empty_line;
        }
        
        start = end + 1;
        end = start;
    }
    
    return found_empty_line;
}

int main() {
    char shm_name1[64], shm_name2[64];
    char sem_name1[64], sem_name2[64];
    
    generate_unique_name("shm1", shm_name1, 1);
    generate_unique_name("shm2", shm_name2, 2);
    generate_unique_name("sem1", sem_name1, 1);
    generate_unique_name("sem2", sem_name2, 2);
    
    int shm_fd1 = shm_open(shm_name1, O_CREAT | O_RDWR, 0666);
    if (shm_fd1 == -1) {
        xwrite(STDERR_FILENO, "Error: shm_open child1 failed\n", 31);
        return 1;
    }
    
    if (ftruncate(shm_fd1, sizeof(shared_data_t)) == -1) {
        xwrite(STDERR_FILENO, "Error: ftruncate child1 failed\n", 32);
        return 1;
    }
    
    shared_data_t *shm1 = mmap(NULL, sizeof(shared_data_t), PROT_READ | PROT_WRITE, 
                              MAP_SHARED, shm_fd1, 0);
    if (shm1 == MAP_FAILED) {
        xwrite(STDERR_FILENO, "Error: mmap child1 failed\n", 27);
        return 1;
    }
    
    memset(shm1, 0, sizeof(shared_data_t));
    
    int shm_fd2 = shm_open(shm_name2, O_CREAT | O_RDWR, 0666);
    if (shm_fd2 == -1) {
        xwrite(STDERR_FILENO, "Error: shm_open child2 failed\n", 31);
        return 1;
    }
    
    if (ftruncate(shm_fd2, sizeof(shared_data_t)) == -1) {
        xwrite(STDERR_FILENO, "Error: ftruncate child2 failed\n", 32);
        return 1;
    }
    
    shared_data_t *shm2 = mmap(NULL, sizeof(shared_data_t), PROT_READ | PROT_WRITE, 
                              MAP_SHARED, shm_fd2, 0);
    if (shm2 == MAP_FAILED) {
        xwrite(STDERR_FILENO, "Error: mmap child2 failed\n", 27);
        return 1;
    }
    
    memset(shm2, 0, sizeof(shared_data_t));
    
    sem_t *sem1 = sem_open(sem_name1, O_CREAT, 0666, 1);
    if (sem1 == SEM_FAILED) {
        xwrite(STDERR_FILENO, "Error: sem_open child1 failed\n", 31);
        return 1;
    }
    
    sem_t *sem2 = sem_open(sem_name2, O_CREAT, 0666, 1);
    if (sem2 == SEM_FAILED) {
        xwrite(STDERR_FILENO, "Error: sem_open child2 failed\n", 31);
        return 1;
    }
    
    char filename1[BUFFER_SIZE];
    char filename2[BUFFER_SIZE];
    
    xwrite(STDOUT_FILENO, "Enter filename for child1: ", 27);
    ssize_t len1 = read(STDIN_FILENO, filename1, sizeof(filename1) - 1);
    if (len1 <= 0) {
        xwrite(STDERR_FILENO, "Error: failed to read filename1\n", 33);
        return 1;
    }
    if (filename1[len1 - 1] == '\n') {
        filename1[len1 - 1] = '\0';
    } else {
        filename1[len1] = '\0';
    }
    
    xwrite(STDOUT_FILENO, "Enter filename for child2: ", 27);
    ssize_t len2 = read(STDIN_FILENO, filename2, sizeof(filename2) - 1);
    if (len2 <= 0) {
        xwrite(STDERR_FILENO, "Error: failed to read filename2\n", 33);
        return 1;
    }
    if (filename2[len2 - 1] == '\n') {
        filename2[len2 - 1] = '\0';
    } else {
        filename2[len2] = '\0';
    }
    
    pid_t pid1 = fork();
    if (pid1 == -1) {
        xwrite(STDERR_FILENO, "Error: fork child1 failed\n", 27);
        return 1;
    } else if (pid1 == 0) {
        char *args[] = {"./child1", filename1, shm_name1, sem_name1, NULL};
        execv(args[0], args);
        xwrite(STDERR_FILENO, "Error: execv child1 failed\n", 28);
        _exit(1);
    }
    
    pid_t pid2 = fork();
    if (pid2 == -1) {
        xwrite(STDERR_FILENO, "Error: fork child2 failed\n", 27);
        return 1;
    } else if (pid2 == 0) {
        char *args[] = {"./child2", filename2, shm_name2, sem_name2, NULL};
        execv(args[0], args);
        xwrite(STDERR_FILENO, "Error: execv child2 failed\n", 28);
        _exit(1);
    }
    
    struct timespec req = {0, 100000000}; 
    nanosleep(&req, NULL);
    
    xwrite(STDOUT_FILENO, "Enter strings (empty line to exit):\n", 37);
    
    char input[BUFFER_SIZE];
    int should_exit = 0;
    
    while (!should_exit) {
        ssize_t bytes_read = read(STDIN_FILENO, input, sizeof(input));
        if (bytes_read <= 0) {
            break;
        }
        
        if (bytes_read == 1 && input[0] == '\n') {
            should_exit = 1;
            break;
        }
        
        should_exit = process_buffer(input, bytes_read, shm1, shm2, sem1, sem2);
    }
    
    if (sem_wait(sem1) == 0) {
        shm1->terminate = 1;
        sem_post(sem1);
    }
    
    if (sem_wait(sem2) == 0) {
        shm2->terminate = 1;
        sem_post(sem2);
    }
    
    waitpid(pid1, NULL, 0);
    waitpid(pid2, NULL, 0);
    
    munmap(shm1, sizeof(shared_data_t));
    munmap(shm2, sizeof(shared_data_t));
    close(shm_fd1);
    close(shm_fd2);
    shm_unlink(shm_name1);
    shm_unlink(shm_name2);
    sem_close(sem1);
    sem_close(sem2);
    sem_unlink(sem_name1);
    sem_unlink(sem_name2);
    
    return 0;
}