#include <utils/utils.h>
#include <swap.h>
#include <commons/collections/list.h>
#include "utils_km.h"


//variables lgobales
t_list *lista_procesos;
t_list* lista_huecos;
t_list* lista_memory_sticks;
pthread_mutex_t mutex_procesos = PTHREAD_MUTEX_INITIALIZER;
char     *scripts_basepath;
uint32_t  instruction_delay_ms;


//buscar el proceso por su id
// FUNCION QUE LA USE DEBE USAR MUTEX
t_proceso_km *search_process(uint32_t pid) {

    for (int i = 0; i < list_size(lista_procesos); i++) {

        t_proceso_km *p = list_get(lista_procesos, i);

        if (p->pid == pid)
            return p;
    }

    return NULL;
}

bool process_exists(uint32_t pid) {

    pthread_mutex_lock(&mutex_procesos);

    for (int i = 0; i < list_size(lista_procesos); i++) {

        t_proceso_km *p = list_get(lista_procesos, i);

        if (p->pid == pid) {

            pthread_mutex_unlock(&mutex_procesos);

            return true;
        }
    }

    pthread_mutex_unlock(&mutex_procesos);
    return false;
}

//liberar el proceso con sus instrucciones
void free_process(t_proceso_km *p) {
    liberar_instrucciones(p->instrucciones);
    free(p);
}

int contar_instrucciones(char **instrucciones) {

    int cantidad = 0;

    while (instrucciones[cantidad] != NULL) {
        cantidad++;
    }

    return cantidad;
}

//crear un proceso
void op_create_process(t_list* valores, int fd, t_log *logger) {
    uint32_t* pid_recibido = list_get(valores, 0);
    char* path_relativo = list_get(valores, 1);

    uint32_t pid = *pid_recibido;

    char *path_completo = malloc(strlen(scripts_basepath) + 1 + strlen(path_relativo) + 1);
    sprintf(path_completo, "%s/%s", scripts_basepath, path_relativo);

    char **instrucciones = load_instructions(path_completo);
    free(path_completo);

    if (!instrucciones) {
        log_error(logger, "No se pudo abrir el script del PID %u", pid);
        int8_t err = RESP_ERR;
        send(fd, &err, sizeof(int8_t), 0);
        return;
    }

    t_proceso_km *p = malloc(sizeof(t_proceso_km));
    p->pid = pid;
    p->instrucciones = instrucciones;
    p->cant_instrucciones = contar_instrucciones(instrucciones);

    pthread_mutex_lock(&mutex_procesos);
    list_add(lista_procesos, p);
    pthread_mutex_unlock(&mutex_procesos);

    log_info(logger, "## PID: %u - Proceso Creado", pid);

    int8_t ok = RESP_OK;
    send(fd, &ok, sizeof(int8_t), 0);
}

//obtener instruccion
void op_get_instruction(t_list* valores, int fd, t_log *logger) {
    uint32_t* pid_recibido = list_get(valores, 0);
    uint32_t* pc_recibido = list_get(valores, 1);

    uint32_t pid = *pid_recibido;
    uint32_t pc = *pc_recibido;

    if (instruction_delay_ms > 0) {
        usleep(instruction_delay_ms * 1000);
    }

    pthread_mutex_lock(&mutex_procesos);

    t_proceso_km *p = search_process(pid);

    char *instruccion = NULL;
    if (p &&
        pc < p->cant_instrucciones &&
        p->instrucciones[pc] != NULL)
    {
        instruccion = strdup(p->instrucciones[pc]);
    }

    pthread_mutex_unlock(&mutex_procesos);

    if (!instruccion) {
        log_error(logger, "PID %u: instruccion %u no encontrada", pid, pc);
        uint32_t len = 1;
        send(fd, &len, sizeof(uint32_t), 0);
        send(fd, "", 1, 0);
        return;
    }

    log_info(logger, "## PID: %u - Obtener instruccion: %u - Instruccion: %s", pid, pc, instruccion);

    uint32_t len = strlen(instruccion) + 1;

    send(fd, &len, sizeof(uint32_t), 0);
    send(fd, instruccion, len, 0);

    free(instruccion);
}
 
//liberar espacio
void op_get_free_space(int fd) {
    uint32_t espacio_mock = 999999;
    send(fd, &espacio_mock, sizeof(uint32_t), 0);
}

//leer memoria
void op_read_mem(int fd, t_log *logger) {
    uint32_t pid, dir_logica, tamanio;
    recv(fd, &pid,        sizeof(uint32_t), MSG_WAITALL);
    recv(fd, &dir_logica, sizeof(uint32_t), MSG_WAITALL);
    recv(fd, &tamanio,    sizeof(uint32_t), MSG_WAITALL);
 
    log_info(logger, "## PID: %u - Lectura - Dir. Fisica: %u - Tamanio: %u",
             pid, dir_logica, tamanio);
 
    int8_t ok = RESP_OK;
    send(fd, &ok, sizeof(int8_t), 0);
}

//escribir memoria
void op_write_mem(int fd, t_log *logger) {
    uint32_t pid, dir_logica, tamanio;
    recv(fd, &pid,        sizeof(uint32_t), MSG_WAITALL);
    recv(fd, &dir_logica, sizeof(uint32_t), MSG_WAITALL);
    recv(fd, &tamanio,    sizeof(uint32_t), MSG_WAITALL);
 
    if (tamanio > 0) {
        uint8_t *data = malloc(tamanio);
        recv(fd, data, tamanio, MSG_WAITALL);
        free(data);
    }
 
    log_info(logger, "## PID: %u - Escritura - Dir. Fisica: %u - Tamanio: %u",
             pid, dir_logica, tamanio);
 
    int8_t ok = RESP_OK;
    send(fd, &ok, sizeof(int8_t), 0);
}

//terminar proceso
void op_end_process(int fd, t_log *logger) {
    uint32_t pid;
    recv(fd, &pid, sizeof(uint32_t), MSG_WAITALL);
 
    pthread_mutex_lock(&mutex_procesos);
    for (int i = 0; i < list_size(lista_procesos); i++) {
        t_proceso_km *p = list_get(lista_procesos, i);
        if (p->pid == pid) {
            list_remove(lista_procesos, i);
            free_process(p);
            break;
        }
    }
    pthread_mutex_unlock(&mutex_procesos);
 
    log_info(logger, "## PID: %u - Proceso finalizado", pid);
 
    int8_t ok = RESP_OK;
    send(fd, &ok, sizeof(int8_t), 0);
}


void *loop_operaciones(void *arg) {
    t_args_ops *datos = (t_args_ops *)arg;
    int fd = datos->fd;
    t_log *logger = datos->logger;
    free(datos);

    while (true) {
        int op = recibir_operacion(fd);

        if (op == -1) {
            break;
        }

        t_list* valores = recibir_paquete(fd);

        switch ((op_code)op) {
            case CREAR_PROCESO:
                op_create_process(valores, fd, logger);
                break;

            case FETCH:
                op_get_instruction(valores, fd, logger);
                break;

            default:
                log_warning(logger, "Op-code desconocido: %d", op);
                break;
        }

        list_destroy_and_destroy_elements(valores, free);
    }

    close(fd);
    return NULL;
}

//asignar cliente
void despachar_cliente(int cliente_fd, t_log *logger) {
    int8_t tipo_modulo;
    recv(cliente_fd, &tipo_modulo, sizeof(int8_t), MSG_WAITALL);

    int8_t ok = RESP_OK;

    switch (tipo_modulo) {
    
            case CPU: {
                int32_t id_cpu;
                recv(cliente_fd, &id_cpu, sizeof(int32_t), MSG_WAITALL);
                log_info(logger, "## CPU %d Conectada", id_cpu);
                send(cliente_fd, &ok, sizeof(int8_t), 0);
    
                t_args_ops *args = malloc(sizeof(t_args_ops));
                args->fd     = cliente_fd;
                args->logger = logger;
                pthread_t hilo;
                pthread_create(&hilo, NULL, loop_operaciones, args);
                pthread_detach(hilo);
                break;
            }
    
            case KERNEL_SCHEDULER: {
                log_info(logger, "## Kernel Scheduler Conectado - FD del socket: %d", cliente_fd);
                send(cliente_fd, &ok, sizeof(int8_t), 0);
    
                t_args_ops *args = malloc(sizeof(t_args_ops));
                args->fd     = cliente_fd;
                args->logger = logger;
                pthread_t hilo;
                pthread_create(&hilo, NULL, loop_operaciones, args);
                pthread_detach(hilo);
                break;
            }
    
           case MEMORY_STICK: {
                int32_t id;
                uint32_t tamanio;
                recv(cliente_fd, &id, sizeof(int32_t), MSG_WAITALL);
                recv(cliente_fd, &tamanio, sizeof(uint32_t), MSG_WAITALL);

                t_memory_stick* ms = malloc(sizeof(t_memory_stick));
                ms->socket = cliente_fd;
                ms->id = id;
                ms->tamanio = tamanio;

                if(list_is_empty(lista_memory_sticks)){
                    ms->base_global = 0;
                }
                else{
                    t_memory_stick* ultimo = list_get(lista_memory_sticks, list_size(lista_memory_sticks) - 1);
                    ms->base_global = ultimo->base_global + ultimo->tamanio;
                }

                list_add(lista_memory_sticks, ms);

                t_hueco* hueco = malloc(sizeof(t_hueco));

                hueco->base = ms->base_global;
                hueco->tamanio = ms->tamanio;

                list_add(lista_huecos, hueco);

                log_info(logger, "## Memory Stick de %u bytes Conectada", tamanio);
                send(cliente_fd, &ok, sizeof(int8_t), 0);
                break;
            }
    
            case SWAP: {
                uint32_t block_size, swap_size;
                recv(cliente_fd, &block_size, sizeof(uint32_t), MSG_WAITALL);
                recv(cliente_fd, &swap_size,  sizeof(uint32_t), MSG_WAITALL);
                log_info(logger, "## SWAP conectado - Block size: %u - Swap size: %u",
                        block_size, swap_size);
                send(cliente_fd, &ok, sizeof(int8_t), 0);
                break;
            }
    
            case IO: {
                log_info(logger, "## IO conectada - FD: %d", cliente_fd);
                send(cliente_fd, &ok, sizeof(int8_t), 0);
                break;
            }
    
            default:
                log_warning(logger, "Modulo desconocido en socket %d", cliente_fd);
                close(cliente_fd);
                break;
        }

}



int main(int argc, char *argv[])
{
    t_log *logger = iniciar_logger("kernel_memory.log", "kmemory");

    if (argc < 2) {
    log_error(logger, "Uso: %s [Archivo Config]", argv[0]);
    return 1;
    }
    t_config *config = iniciar_config(argv[1]);

    char *puertokm_sv    = config_get_string_value(config, "PUERTOKM_SV");
    scripts_basepath     = config_get_string_value(config, "SCRIPTS_BASEPATH");
    instruction_delay_ms = (uint32_t)config_get_int_value(config, "INSTRUCTION_DELAY");
 
    lista_procesos = list_create();
    lista_huecos = list_create();
    lista_memory_sticks = list_create();
 
    int server_fd = iniciar_servidor(logger, puertokm_sv);
    
    while (true) {
        int cliente_fd = esperar_cliente(logger, server_fd);
        if (cliente_fd == -1) continue;
 
        despachar_cliente(cliente_fd, logger);
    }

    close(server_fd);
    list_destroy_and_destroy_elements(lista_procesos, (void *)free_process);
    config_destroy(config);
    log_destroy(logger);
    return 0;

}