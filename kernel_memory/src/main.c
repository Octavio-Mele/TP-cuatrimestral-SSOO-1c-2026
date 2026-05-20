#include <utils/utils.h>
#include <swap.h>
#include <commons/collections/list.h>
#include "kernel_memory.h"
#include "estructuras.h"
#include "scripts.h"

//variables lgobales
t_list *lista_procesos;
pthread_mutex_t mutex_procesos = PTHREAD_MUTEX_INITIALIZER;
char     *scripts_basepath;
uint32_t  instruction_delay_ms;

//busca el proceso por su id
static t_proceso_km *buscar_proceso(uint32_t pid) {
    for (int i = 0; i < list_size(lista_procesos); i++) {
        t_proceso_km *p = list_get(lista_procesos, i);
        if (p->pid == pid) return p;
    }
    return NULL;
}

//libera el proceso con sus instrucciones
static void liberar_proceso(t_proceso_km *p) {
    liberar_instrucciones(p->instrucciones);
    free(p);
}

//crea un proceso
void op_create_process(int fd, t_log *logger) {
    uint32_t pid;
    recv(fd, &pid, sizeof(uint32_t), MSG_WAITALL);

    uint32_t len_path;
    recv(fd, &len_path, sizeof(uint32_t), MSG_WAITALL);
    char *path_relativo = malloc(len_path);
    recv(fd, path_relativo, len_path, MSG_WAITALL);

}

int main(int argc, char *argv[])
{
    char *ip;
    char *puertokm_sv;
    int server_fd;
    int cliente_fd;

    t_log *logger;

    t_config *config;

    // logger
    logger = iniciar_logger("kernel_memory.log", "kmemory");

    // config
    config = iniciar_config("kernel_memory.config");
    ip = config_get_string_value(config, "IP");
    puertokm_sv = config_get_string_value(config, "PUERTOKM_SV");

    // server
    server_fd = iniciar_servidor(logger, puertokm_sv);

    while (true)

    {
        cliente_fd = esperar_cliente(logger, server_fd);
        if (cliente_fd == -1)
            continue;

        pthread_t hilo_cliente;
        t_args_cliente *datos = malloc(sizeof(t_args_cliente));
        datos->cliente_fd = cliente_fd;
        datos->logger = logger;

        pthread_create(&hilo_cliente, NULL, atender_cliente, datos);
        pthread_detach(hilo_cliente);
    }

    close(cliente_fd);
    close(server_fd);
    config_destroy(config);
    log_destroy(logger);
    return 0;
}