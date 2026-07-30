#include <utils/utils.h>
#include <swap.h>
#include <commons/collections/list.h>
#include "utils_km.h"
typedef struct
{
    t_segmento *segmento;
    void *datos;
    uint32_t nueva_base;
} t_movimiento_compactacion;

static bool segmento_base_menor(void *a, void *b)
{
    t_segmento *segmento_a = (t_segmento *)a;
    t_segmento *segmento_b = (t_segmento *)b;

    return segmento_a->base < segmento_b->base;
}

// variables lgobales
t_list *lista_procesos;
t_list *lista_huecos;
t_list *lista_memory_sticks;
pthread_mutex_t mutex_procesos = PTHREAD_MUTEX_INITIALIZER;
pthread_mutex_t mutex_huecos = PTHREAD_MUTEX_INITIALIZER;
pthread_mutex_t mutex_sticks = PTHREAD_MUTEX_INITIALIZER;
sem_t sem_desalojo_cpus_ok;
char *scripts_basepath;
uint32_t instruction_delay_ms;
uint32_t segment_max_size;
uint32_t compaction_delay_ms;
t_alloc_strategy alloc_strategy; // best o worst

int ks_fd = -1;
int ks_io_fd = -1;
bool memoria_corrupta_notificada = false;
pthread_mutex_t mutex_bsod = PTHREAD_MUTEX_INITIALIZER;
int swap_conn_fd = -1;
uint32_t swap_block_size_km = 0;
uint32_t swap_total_size_km = 0;
t_list *lista_bloques_libres_swap; // uint32_t* con los índices de bloque libres
pthread_mutex_t mutex_bloques_swap = PTHREAD_MUTEX_INITIALIZER;
pthread_mutex_t mutex_swap_conn = PTHREAD_MUTEX_INITIALIZER; // serializa el uso del socket de swap

// buscar el proceso por su id
//  FUNCION QUE LA USE DEBE USAR MUTEX
t_proceso_km *search_process(uint32_t pid)
{
    for (int i = 0; i < list_size(lista_procesos); i++)
    {

        t_proceso_km *p = list_get(lista_procesos, i);
        if (p->pid == pid)
            return p;
    }

    return NULL;
}

bool process_exists(uint32_t pid)
{

    pthread_mutex_lock(&mutex_procesos);

    for (int i = 0; i < list_size(lista_procesos); i++)
    {

        t_proceso_km *p = list_get(lista_procesos, i);

        if (p->pid == pid)
        {

            pthread_mutex_unlock(&mutex_procesos);

            return true;
        }
    }

    pthread_mutex_unlock(&mutex_procesos);
    return false;
}

// liberar el proceso con sus instrucciones
void free_process(t_proceso_km *p)
{
    liberar_instrucciones(p->instrucciones);
    list_destroy_and_destroy_elements(p->tabla_segmentos, free);      // NUEVO
    list_destroy_and_destroy_elements(p->tabla_segmentos_swap, free); // NUEVO
    free(p);
    usleep(50 * 1000);
}

int contar_instrucciones(char **instrucciones)
{

    int cantidad = 0;

    while (instrucciones[cantidad] != NULL)
    {
        cantidad++;
    }

    return cantidad;
}

// crear un proceso
void op_create_process(t_list *valores, int fd, t_log *logger)
{
    uint32_t *pid_recibido = list_get(valores, 0);
    char *path_relativo = list_get(valores, 1);

    uint32_t pid = *pid_recibido;

    char *path_completo = malloc(strlen(scripts_basepath) + 1 + strlen(path_relativo) + 1);
    sprintf(path_completo, "%s/%s", scripts_basepath, path_relativo);

    char **instrucciones = load_instructions(path_completo);
    free(path_completo);

    if (!instrucciones)
    {
        log_error(logger, "No se pudo abrir el script del PID %u", pid);
        int8_t err = RESP_ERR;
        send(fd, &err, sizeof(int8_t), 0);
        return;
    }

    t_proceso_km *p = malloc(sizeof(t_proceso_km));
    p->pid = pid;
    p->instrucciones = instrucciones;
    p->cant_instrucciones = contar_instrucciones(instrucciones);
    p->tabla_segmentos = list_create();
    p->tabla_segmentos_swap = list_create(); // NUEVO
    memset(&p->registros, 0, sizeof(t_registros));
    pthread_mutex_lock(&mutex_procesos);
    list_add(lista_procesos, p);
    pthread_mutex_unlock(&mutex_procesos);

    log_info(logger, "## PID: %u - Proceso Creado", pid);

    int8_t ok = RESP_OK;
    send(fd, &ok, sizeof(int8_t), 0);
}

// obtener instruccion
void op_get_instruction(t_list *valores, int fd, t_log *logger)
{
    uint32_t *pid_recibido = list_get(valores, 0);
    uint32_t *pc_recibido = list_get(valores, 1);

    uint32_t pid = *pid_recibido;
    uint32_t pc = *pc_recibido;

    if (instruction_delay_ms > 0)
    {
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

    if (!instruccion)
    {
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

// NUEVO: le devuelve a la CPU la lista completa de Memory Sticks conectados
void op_consultar_sticks(int fd)
{
    pthread_mutex_lock(&mutex_sticks);

    uint32_t cantidad = list_size(lista_memory_sticks);
    t_paquete *paquete = crear_paquete(CONSULTAR_MEMORY_STICKS);
    agregar_a_paquete(paquete, &cantidad, sizeof(uint32_t));

    for (uint32_t i = 0; i < cantidad; i++)
    {
        t_memory_stick *ms = list_get(lista_memory_sticks, i);
        t_stick_info info;
        info.id = ms->id;
        info.base_global = ms->base_global;
        info.tamanio = ms->tamanio;
        info.puerto_cpu = ms->puerto_cpu;
        strcpy(info.ip, ms->ip);
        agregar_a_paquete(paquete, &info, sizeof(t_stick_info));
    }

    pthread_mutex_unlock(&mutex_sticks);

    enviar_paquete(paquete, fd);
    eliminar_paquete(paquete);
}

// liberar espacio
void op_get_free_space(int fd)
{
    pthread_mutex_lock(&mutex_huecos);
    uint32_t total = 0;
    for (int i = 0; i < list_size(lista_huecos); i++)
    {
        t_hueco *h = list_get(lista_huecos, i);
        total += h->tamanio;
    }
    pthread_mutex_unlock(&mutex_huecos);
    send(fd, &total, sizeof(uint32_t), 0);
}

// crear segmento mem_alloc
void op_create_segment(t_list *valores, int fd, t_log *logger)
{
    uint32_t *pid_recv = list_get(valores, 0);
    uint32_t *id_seg = list_get(valores, 1);
    uint32_t *tam_seg = list_get(valores, 2);
    uint32_t pid = *pid_recv;
    uint32_t id = *id_seg;
    uint32_t tamanio = *tam_seg;

    // Validar tamaño máximo de segmento
    if (tamanio > segment_max_size)
    {
        log_error(logger, "PID %u: Segmento %u excede tamaño máximo (%u > %u)",
                  pid, id, tamanio, segment_max_size);
        int8_t err = RESP_ERR;
        send(fd, &err, sizeof(int8_t), 0);
        return;
    }

    pthread_mutex_lock(&mutex_huecos);
    t_hueco *hueco = buscar_hueco(tamanio);

    if (!hueco)
    {
        // ¿Hay espacio total pero no contiguo? → compactación
        uint32_t espacio_total = 0;
        for (int i = 0; i < list_size(lista_huecos); i++)
        {
            t_hueco *h = list_get(lista_huecos, i);
            espacio_total += h->tamanio;
        }
        pthread_mutex_unlock(&mutex_huecos);

        if (espacio_total >= tamanio && ks_fd != -1)
        {
            log_info(logger, "## Solicitando compactacion al Kernel Scheduler");

            t_paquete *pedido_compactar = crear_paquete(COMPACTAR);
            enviar_paquete(pedido_compactar, ks_fd);
            eliminar_paquete(pedido_compactar);

            sem_wait(&sem_desalojo_cpus_ok); // se destraba en loop_operaciones cuando llega DESALOJO_CPUS_OK

            // Realizar la compactación
            if (compaction_delay_ms > 0)
                usleep(compaction_delay_ms * 1000);

            // Reorganizar: colocar todos los segmentos al inicio
            pthread_mutex_lock(&mutex_procesos);
            pthread_mutex_lock(&mutex_huecos);

            uint32_t cursor = 0;
            bool error_compactacion = false;
            t_list *movimientos = list_create();

            /*
            * Primera etapa:
            * leer y respaldar todos los segmentos antes de escribir.
            */
            /*
            * La compactacion debe conservar el orden físico anterior.
            * Primero reunimos todos los segmentos y los ordenamos por base.
            */
            t_list *segmentos_ordenados = list_create();

            for (int i = 0; i < list_size(lista_procesos); i++)
            {
                t_proceso_km *proc = list_get(lista_procesos, i);

                for (int j = 0; j < list_size(proc->tabla_segmentos); j++)
                {
                    t_segmento *seg = list_get(proc->tabla_segmentos, j);
                    list_add(segmentos_ordenados, seg);
                }
            }

            list_sort(segmentos_ordenados, segmento_base_menor);

            /*
            * Respaldamos los segmentos siguiendo su orden físico.
            */
            for (int i = 0; i < list_size(segmentos_ordenados); i++)
            {
                t_segmento *seg = list_get(segmentos_ordenados, i);

                t_movimiento_compactacion *movimiento =
                    malloc(sizeof(t_movimiento_compactacion));

                movimiento->segmento = seg;
                movimiento->nueva_base = cursor;
                movimiento->datos =
                    leer_de_sticks(seg->base, seg->limite, logger);

                if (movimiento->datos == NULL)
                {
                    log_error(
                        logger,
                        "Compactacion: fallo al respaldar el segmento %u",
                        seg->id_segmento
                    );

                    free(movimiento);
                    error_compactacion = true;
                    break;
                }

                list_add(movimientos, movimiento);
                cursor += seg->limite;
            }

            /*
            * Sólo destruimos la lista auxiliar.
            * Sus elementos pertenecen a las tablas de segmentos.
            */
            list_destroy(segmentos_ordenados);

            /*
            * Si falló alguna lectura, se aborta sin modificar las bases
            * ni sobrescribir la memoria.
            */
            if (error_compactacion)
            {
                for (int i = 0; i < list_size(movimientos); i++)
                {
                    t_movimiento_compactacion *movimiento = list_get(movimientos, i);
                    free(movimiento->datos);
                    free(movimiento);
                }

                list_destroy(movimientos);

                pthread_mutex_unlock(&mutex_huecos);
                pthread_mutex_unlock(&mutex_procesos);

                int8_t respuesta = RESP_ERR;
                send(fd, &respuesta, sizeof(int8_t), 0);
                return;
            }

            /*
            * Segunda etapa:
            * todos los datos ya están respaldados, así que ahora se
            * pueden escribir sin pisar segmentos todavía no leídos.
            */
            for (int i = 0; i < list_size(movimientos); i++)
            {
                t_movimiento_compactacion *movimiento = list_get(movimientos, i);

                if (movimiento->segmento->base != movimiento->nueva_base)
                {
                    escribir_en_sticks(movimiento->nueva_base, movimiento->datos, movimiento->segmento->limite, logger);
                    movimiento->segmento->base = movimiento->nueva_base;
                }
            }

            /*
            * Liberar los buffers temporales.
            */
            for (int i = 0; i < list_size(movimientos); i++)
            {
                t_movimiento_compactacion *movimiento = list_get(movimientos, i);
                free(movimiento->datos);
                free(movimiento);
            }

            list_destroy(movimientos);

            /*
            * Reconstruir los huecos después de mover todos los segmentos.
            */
            list_destroy_and_destroy_elements(lista_huecos, free);
            lista_huecos = list_create();

            // El espacio libre queda al final
            uint32_t memoria_total = 0;
            for (int i = 0; i < list_size(lista_memory_sticks); i++)
            {
                t_memory_stick *ms = list_get(lista_memory_sticks, i);
                memoria_total += ms->tamanio;
            }

            if (cursor < memoria_total)
            {
                t_hueco *hueco_final = malloc(sizeof(t_hueco));
                hueco_final->base = cursor;
                hueco_final->tamanio = memoria_total - cursor;
                list_add(lista_huecos, hueco_final);
            }

            pthread_mutex_unlock(&mutex_huecos);
            pthread_mutex_unlock(&mutex_procesos);

            // Notificar al KS que terminó la compactación
            t_paquete *fin_comp = crear_paquete(COMPACTAR_OK);
            enviar_paquete(fin_comp, ks_fd);
            eliminar_paquete(fin_comp);

            notificar_memoria_disponible(logger); // NUEVO: reintentar des-suspensión tras compactar

            // Reintentar la allocación
            pthread_mutex_lock(&mutex_huecos);
            hueco = buscar_hueco(tamanio);
            if (!hueco)
            {
                pthread_mutex_unlock(&mutex_huecos);
                log_error(logger, "PID %u: Sin espacio incluso tras compactar", pid);
                int8_t err = RESP_ERR;
                send(fd, &err, sizeof(int8_t), 0);
                return;
            }
        }
        else
        {
            log_error(logger, "PID %u: Sin espacio disponible para segmento %u", pid, id);
            int8_t err = RESP_ERR;
            send(fd, &err, sizeof(int8_t), 0);
            return;
        }
    }

    // Asignar el segmento en el hueco encontrado
    uint32_t base_asignada = hueco->base;

    // Reducir o eliminar el hueco
    if (hueco->tamanio == tamanio)
    {
        // Eliminarlo de la lista
        for (int i = 0; i < list_size(lista_huecos); i++)
        {
            if (list_get(lista_huecos, i) == hueco)
            {
                list_remove(lista_huecos, i);
                free(hueco);
                break;
            }
        }
    }
    else
    {
        hueco->base += tamanio;
        hueco->tamanio -= tamanio;
    }
    pthread_mutex_unlock(&mutex_huecos);

    // Crear el segmento en la tabla del proceso
    pthread_mutex_lock(&mutex_procesos);
    t_proceso_km *proc = search_process(pid);
    if (proc)
    {
        t_segmento *seg = malloc(sizeof(t_segmento));
        seg->id_segmento = id;
        seg->base = base_asignada;
        seg->limite = tamanio;
        list_add(proc->tabla_segmentos, seg);
    }
    pthread_mutex_unlock(&mutex_procesos);

    log_info(logger, "## PID: %u - Segmento Creado %u - Tamaño: %u", pid, id, tamanio);

    int8_t ok = RESP_OK;
    send(fd, &ok, sizeof(int8_t), 0);
    send(fd, &base_asignada, sizeof(uint32_t), 0);
}

// deletear segmento mem_free
void op_delete_segment(t_list *valores, int fd, t_log *logger)
{
    uint32_t *pid_recv = list_get(valores, 0);
    uint32_t *id_seg = list_get(valores, 1);
    uint32_t pid = *pid_recv;
    uint32_t id = *id_seg;

    pthread_mutex_lock(&mutex_procesos);
    t_proceso_km *proc = search_process(pid);
    if (!proc)
    {
        pthread_mutex_unlock(&mutex_procesos);
        log_error(logger, "op_delete_segment: PID %u no encontrado", pid);
        int8_t err = RESP_ERR;
        send(fd, &err, sizeof(int8_t), 0);
        return;
    }

    // Buscar y remover el segmento de la tabla
    t_segmento *seg_a_liberar = NULL;
    for (int i = 0; i < list_size(proc->tabla_segmentos); i++)
    {
        t_segmento *s = list_get(proc->tabla_segmentos, i);
        if (s->id_segmento == id)
        {
            seg_a_liberar = list_remove(proc->tabla_segmentos, i);
            break;
        }
    }
    pthread_mutex_unlock(&mutex_procesos);

    if (!seg_a_liberar)
    {
        log_error(logger, "PID %u: segmento %u no encontrado en tabla", pid, id);
        int8_t err = RESP_ERR;
        send(fd, &err, sizeof(int8_t), 0);
        return;
    }

    // Liberar el espacio en la lista de huecos
    pthread_mutex_lock(&mutex_huecos);
    liberar_segmento_en_huecos(seg_a_liberar->base, seg_a_liberar->limite);
    pthread_mutex_unlock(&mutex_huecos);

    free(seg_a_liberar);

    log_info(logger, "## PID: %u - Segmento %u eliminado", pid, id);

    int8_t ok = RESP_OK;
    send(fd, &ok, sizeof(int8_t), 0);

    notificar_memoria_disponible(logger); // NUEVO
}

// leer memoria
void op_read_mem(t_list *valores, int fd, t_log *logger)
{
    uint32_t *pid_recv = list_get(valores, 0);
    uint32_t *dir_logica_recv = list_get(valores, 1);
    uint32_t *tamanio_recv = list_get(valores, 2);
    uint32_t pid = *pid_recv, dir_logica = *dir_logica_recv, tamanio = *tamanio_recv;

    pthread_mutex_lock(&mutex_procesos);
    t_proceso_km *proc = search_process(pid);

    if (!proc)
    {
        pthread_mutex_unlock(&mutex_procesos);
        log_error(logger, "op_read_mem: PID %u no encontrado", pid);
        int8_t err = RESP_ERR;
        send(fd, &err, sizeof(int8_t), 0);
        return;
    }

    uint32_t dir_fisica = traducir_direccion(proc, dir_logica, tamanio);
    pthread_mutex_unlock(&mutex_procesos);

    if (dir_fisica == UINT32_MAX)
    {
        log_error(logger, "PID %u: SEG_FAULT en lectura dir_logica=%u tam=%u", pid, dir_logica, tamanio);
        int8_t err = RESP_ERR;
        send(fd, &err, sizeof(int8_t), 0);
        return;
    }

    log_info(logger, "## PID: %u - Lectura - Dir. Fisica: %u - Tamaño: %u", pid, dir_fisica, tamanio);

    uint8_t *datos = leer_de_sticks(dir_fisica, tamanio, logger);
    if (!datos)
    {
        int8_t err = RESP_ERR;
        send(fd, &err, sizeof(int8_t), 0);
        return;
    }

    int8_t ok = RESP_OK;
    send(fd, &ok, sizeof(int8_t), 0);
    send(fd, &tamanio, sizeof(uint32_t), 0);
    send(fd, datos, tamanio, 0);
    free(datos);
}

// escribir memoria

void op_write_mem(t_list *valores, int fd, t_log *logger)
{
    uint32_t *pid_recv = list_get(valores, 0);
    uint32_t *dir_logica_recv = list_get(valores, 1);
    uint32_t *tamanio_recv = list_get(valores, 2);
    uint32_t pid = *pid_recv, dir_logica = *dir_logica_recv, tamanio = *tamanio_recv;
    void *data = list_get(valores, 3);

    pthread_mutex_lock(&mutex_procesos);
    t_proceso_km *proc = search_process(pid);

    if (!proc)
    {
        pthread_mutex_unlock(&mutex_procesos);
        log_error(logger, "op_write_mem: PID %u no encontrado", pid);
        int8_t err = RESP_ERR;
        send(fd, &err, sizeof(int8_t), 0);
        return;
    }

    uint32_t dir_fisica = traducir_direccion(proc, dir_logica, tamanio);
    pthread_mutex_unlock(&mutex_procesos);

    if (dir_fisica == UINT32_MAX)
    {
        log_error(logger, "PID %u: SEG_FAULT en escritura dir_logica=%u tam=%u", pid, dir_logica, tamanio);
        int8_t err = RESP_ERR;
        send(fd, &err, sizeof(int8_t), 0);
        return;
    }

    log_info(logger, "## PID: %u - Escritura - Dir. Fisica: %u - Tamaño: %u", pid, dir_fisica, tamanio);

    escribir_en_sticks(dir_fisica, data, tamanio, logger);
    int8_t ok = RESP_OK;
    send(fd, &ok, sizeof(int8_t), 0);
}

// terminar proceso
void op_end_process(t_list *valores, int fd, t_log *logger)
{
    uint32_t *pid_recv = list_get(valores, 0);
    uint32_t pid = *pid_recv;

    pthread_mutex_lock(&mutex_procesos);
    t_proceso_km *p = NULL;
    int idx = -1;
    for (int i = 0; i < list_size(lista_procesos); i++)
    {
        t_proceso_km *proc = list_get(lista_procesos, i);
        if (proc->pid == pid)
        {
            p = proc;
            idx = i;
            break;
        }
    }

    if (!p)
    {
        pthread_mutex_unlock(&mutex_procesos);
        log_error(logger, "op_end_process: PID %u no encontrado", pid);
        int8_t err = RESP_ERR;
        send(fd, &err, sizeof(int8_t), 0);
        return;
    }

    // Liberar segmentos en la lista de huecos
    pthread_mutex_lock(&mutex_huecos);
    for (int i = 0; i < list_size(p->tabla_segmentos); i++)
    {
        t_segmento *seg = list_get(p->tabla_segmentos, i);
        liberar_segmento_en_huecos(seg->base, seg->limite);
    }
    pthread_mutex_unlock(&mutex_huecos);

    list_remove(lista_procesos, idx);
    pthread_mutex_unlock(&mutex_procesos);

    log_info(logger, "## PID: %u - Proceso finalizado", pid);
    free_process(p);

    int8_t ok = RESP_OK;
    send(fd, &ok, sizeof(int8_t), 0);

    notificar_memoria_disponible(logger); // NUEVO
}

// NUEVO: SUSPENDER_PROCESO — mueve todos los segmentos del proceso a SWAP
void op_suspend_process(t_list *valores, int fd, t_log *logger)
{
    uint32_t *pid_recv = list_get(valores, 0);
    uint32_t pid = *pid_recv;

    pthread_mutex_lock(&mutex_procesos);
    t_proceso_km *proc = search_process(pid);
    if (!proc)
    {
        pthread_mutex_unlock(&mutex_procesos);
        log_error(logger, "op_suspend_process: PID %u no encontrado", pid);
        int8_t err = RESP_ERR;
        send(fd, &err, sizeof(int8_t), 0);
        return;
    }

    // nada que mover
    if (list_is_empty(proc->tabla_segmentos))
    {
        pthread_mutex_unlock(&mutex_procesos);
        int8_t ok = RESP_OK;
        send(fd, &ok, sizeof(int8_t), 0);
        return;
    }

    // 1) chequear que haya bloques de swap suficientes para TODOS los segmentos antes de tocar nada
    uint32_t bloques_necesarios = 0;
    for (int i = 0; i < list_size(proc->tabla_segmentos); i++)
    {
        t_segmento *seg = list_get(proc->tabla_segmentos, i);
        bloques_necesarios += (seg->limite + swap_block_size_km - 1) / swap_block_size_km;
    }

    pthread_mutex_lock(&mutex_bloques_swap);
    if ((uint32_t)list_size(lista_bloques_libres_swap) < bloques_necesarios)
    {
        pthread_mutex_unlock(&mutex_bloques_swap);
        pthread_mutex_unlock(&mutex_procesos);
        log_error(logger, "PID %u: no hay espacio en SWAP para suspenderlo", pid);
        int8_t err = RESP_ERR;
        send(fd, &err, sizeof(int8_t), 0);
        return;
    }

    // 2) por cada segmento: leerlo de los sticks, volcarlo a SWAP bloque por bloque, y liberar la memoria principal
    t_list *pendientes_liberar = list_create(); // t_hueco* temporales (base/tamanio)
    int cantidad_segmentos = list_size(proc->tabla_segmentos);
    for (int i = cantidad_segmentos - 1; i >= 0; i--)
    {
        t_segmento *seg = list_remove(proc->tabla_segmentos, i);

        uint8_t *datos = leer_de_sticks(seg->base, seg->limite, logger);

        if (!datos)
        {
            log_error(logger,
                      "PID %u: fallo al leer segmento %u desde los Memory Sticks al intentar suspender",
                      pid, seg->id_segmento);

            // devolvemos el segmento a la tabla para no perderlo, liberamos lo tomado y cortamos
            list_add(proc->tabla_segmentos, seg);
            pthread_mutex_unlock(&mutex_bloques_swap);
            pthread_mutex_unlock(&mutex_procesos);

            int8_t err = RESP_ERR;
            send(fd, &err, sizeof(int8_t), 0);
            return;
        }

        t_segmento_swap *seg_swap = malloc(sizeof(t_segmento_swap));
        seg_swap->id_segmento = seg->id_segmento;
        seg_swap->tamanio = seg->limite;
        seg_swap->bloques = list_create();

        uint32_t restante = seg->limite;
        uint32_t offset = 0;
        // Antes del loop, agregar:
        pthread_mutex_lock(&mutex_swap_conn);
        while (restante > 0)
        {
            uint32_t *idx = list_remove(lista_bloques_libres_swap, 0);
            list_add(seg_swap->bloques, idx);

            uint8_t buffer_bloque[swap_block_size_km];
            memset(buffer_bloque, 0, swap_block_size_km);
            uint32_t a_copiar = restante < swap_block_size_km ? restante : swap_block_size_km;
            memcpy(buffer_bloque, datos + offset, a_copiar);

            t_paquete *pkt = crear_paquete((op_code)OP_SWAP_WRITE_BLOCK);
            agregar_a_paquete(pkt, idx, sizeof(uint32_t));
            agregar_a_paquete(pkt, &swap_block_size_km, sizeof(uint32_t));
            agregar_a_paquete(pkt, buffer_bloque, swap_block_size_km);
            enviar_paquete(pkt, swap_conn_fd);
            eliminar_paquete(pkt);

            int8_t resp_swap;
            recv(swap_conn_fd, &resp_swap, sizeof(int8_t), MSG_WAITALL);

            offset += a_copiar;
            restante -= a_copiar;
        }
        pthread_mutex_unlock(&mutex_swap_conn);

        free(datos);
        t_hueco *pendiente = malloc(sizeof(t_hueco));
        pendiente->base = seg->base;
        pendiente->tamanio = seg->limite;
        list_add(pendientes_liberar, pendiente);
        free(seg);
        list_add(proc->tabla_segmentos_swap, seg_swap);
    }

    pthread_mutex_unlock(&mutex_bloques_swap);

    pthread_mutex_lock(&mutex_huecos);
    for (int i = 0; i < list_size(pendientes_liberar); i++)
    {
        t_hueco *p = list_get(pendientes_liberar, i);
        liberar_segmento_en_huecos(p->base, p->tamanio);
    }
    pthread_mutex_unlock(&mutex_huecos);
    list_destroy_and_destroy_elements(pendientes_liberar, free);

    pthread_mutex_unlock(&mutex_procesos);

    log_info(logger, "## PID: %u - Segmentos movidos a SWAP", pid);

    int8_t ok = RESP_OK;
    send(fd, &ok, sizeof(int8_t), 0);
}

// NUEVO: DESSUSPENDER_PROCESO — intenta reconstruir todos los segmentos del proceso EN MEMORIA PRINCIPAL,
// sin pedir compactación. Si no entra todo, no mueve nada (todo o nada) y responde RESP_ERR.
void op_unsuspend_process(t_list *valores, int fd, t_log *logger)
{
    uint32_t *pid_recv = list_get(valores, 0);
    uint32_t pid = *pid_recv;

    pthread_mutex_lock(&mutex_procesos);
    t_proceso_km *proc = search_process(pid);
    if (!proc)
    {
        pthread_mutex_unlock(&mutex_procesos);
        log_error(logger, "op_unsuspend_process: PID %u no encontrado", pid);
        int8_t err = RESP_ERR;
        send(fd, &err, sizeof(int8_t), 0);
        return;
    }

    if (list_is_empty(proc->tabla_segmentos_swap))
    {
        pthread_mutex_unlock(&mutex_procesos);
        int8_t ok = RESP_OK;
        send(fd, &ok, sizeof(int8_t), 0);
        return;
    }

    // 1) simular la asignación sobre una COPIA de los huecos, sin tocar la real ni pedir compactación
    pthread_mutex_lock(&mutex_huecos);
    t_list *copia_huecos = list_create();
    for (int i = 0; i < list_size(lista_huecos); i++)
    {
        t_hueco *h = list_get(lista_huecos, i);
        t_hueco *copia = malloc(sizeof(t_hueco));
        copia->base = h->base;
        copia->tamanio = h->tamanio;
        list_add(copia_huecos, copia);
    }
    pthread_mutex_unlock(&mutex_huecos);

    uint32_t *bases_asignadas = malloc(sizeof(uint32_t) * list_size(proc->tabla_segmentos_swap));
    bool entra_todo = true;

    for (int i = 0; i < list_size(proc->tabla_segmentos_swap) && entra_todo; i++)
    {
        t_segmento_swap *ss = list_get(proc->tabla_segmentos_swap, i);

        t_hueco *elegido = NULL;
        for (int j = 0; j < list_size(copia_huecos); j++)
        {
            t_hueco *h = list_get(copia_huecos, j);
            if (h->tamanio < ss->tamanio)
                continue;
            if (elegido == NULL)
            {
                elegido = h;
                continue;
            }
            if (alloc_strategy == ALLOC_BEST_FIT)
            {
                if (h->tamanio < elegido->tamanio)
                    elegido = h;
            }
            else
            {
                if (h->tamanio > elegido->tamanio)
                    elegido = h;
            }
        }

        if (!elegido)
        {
            entra_todo = false;
            break;
        }

        bases_asignadas[i] = elegido->base;
        elegido->base += ss->tamanio;
        elegido->tamanio -= ss->tamanio;
    }

    list_destroy_and_destroy_elements(copia_huecos, free);

    if (!entra_todo)
    {
        pthread_mutex_unlock(&mutex_procesos);
        free(bases_asignadas);
        log_info(logger, "## PID: %u - Aun no hay espacio contiguo para des-suspender", pid);
        int8_t err = RESP_ERR;
        send(fd, &err, sizeof(int8_t), 0);
        return;
    }

    // 2) entra todo: aplicar de verdad sobre lista_huecos, leer de SWAP y escribir en los sticks
    pthread_mutex_lock(&mutex_huecos);
    int cantidad_segmentos_swap = list_size(proc->tabla_segmentos_swap);
    for (int i = cantidad_segmentos_swap - 1; i >= 0; i--)
    {
        t_segmento_swap *ss = list_remove(proc->tabla_segmentos_swap, i);
        uint32_t base_nueva = bases_asignadas[i];

        // reservar el espacio real (mismo algoritmo que op_create_segment)
        t_hueco *hueco = buscar_hueco(ss->tamanio); // por construcción, alguno alcanza
        if (hueco->base == base_nueva || hueco->tamanio == ss->tamanio)
        {
            if (hueco->tamanio == ss->tamanio)
            {
                for (int k = 0; k < list_size(lista_huecos); k++)
                {
                    if (list_get(lista_huecos, k) == hueco)
                    {
                        list_remove(lista_huecos, k);
                        free(hueco);
                        break;
                    }
                }
            }
            else
            {
                hueco->base += ss->tamanio;
                hueco->tamanio -= ss->tamanio;
            }
        }

        // leer de SWAP bloque por bloque y reconstruir el contenido
        uint8_t *datos = malloc(ss->tamanio);
        uint32_t offset = 0;
        pthread_mutex_lock(&mutex_swap_conn);
        for (int b = 0; b < list_size(ss->bloques); b++)
        {
            uint32_t *idx = list_get(ss->bloques, b);

            t_paquete *pkt = crear_paquete((op_code)OP_SWAP_READ_BLOCK);
            agregar_a_paquete(pkt, idx, sizeof(uint32_t));
            enviar_paquete(pkt, swap_conn_fd);
            eliminar_paquete(pkt);

            uint32_t tam_bloque;
            recv(swap_conn_fd, &tam_bloque, sizeof(uint32_t), MSG_WAITALL);
            uint8_t *bloque = malloc(tam_bloque);
            recv(swap_conn_fd, bloque, tam_bloque, MSG_WAITALL);

            uint32_t a_copiar = (ss->tamanio - offset) < tam_bloque ? (ss->tamanio - offset) : tam_bloque;
            memcpy(datos + offset, bloque, a_copiar);
            offset += a_copiar;
            free(bloque);
        }
        pthread_mutex_unlock(&mutex_swap_conn);

        escribir_en_sticks(base_nueva, datos, ss->tamanio, logger);
        free(datos);

        // devolver los bloques de swap al pool de libres
        pthread_mutex_lock(&mutex_bloques_swap);
        for (int b = 0; b < list_size(ss->bloques); b++)
            list_add(lista_bloques_libres_swap, list_get(ss->bloques, b));
        pthread_mutex_unlock(&mutex_bloques_swap);
        list_destroy(ss->bloques);

        // recrear el segmento en la tabla real del proceso
        t_segmento *seg = malloc(sizeof(t_segmento));
        seg->id_segmento = ss->id_segmento;
        seg->base = base_nueva;
        seg->limite = ss->tamanio;
        list_add(proc->tabla_segmentos, seg);

        free(ss);
    }
    pthread_mutex_unlock(&mutex_huecos);
    pthread_mutex_unlock(&mutex_procesos);

    free(bases_asignadas);

    log_info(logger, "## PID: %u - Segmentos restaurados desde SWAP", pid);

    int8_t ok = RESP_OK;
    send(fd, &ok, sizeof(int8_t), 0);
}

// guardar contexto
void op_save_context(t_list *valores, int fd, t_log *logger)
{
    uint32_t *pid_recv = list_get(valores, 0);
    t_registros *regs = list_get(valores, 1);
    uint32_t pid = *pid_recv;

    pthread_mutex_lock(&mutex_procesos);
    t_proceso_km *proc = search_process(pid);
    if (proc)
    {
        memcpy(&proc->registros, regs, sizeof(t_registros));
    }
    pthread_mutex_unlock(&mutex_procesos);

    log_info(logger, "## PID: %u - Contexto guardado (PC=%u)", pid, regs->PC);

    int8_t ok = RESP_OK;
    send(fd, &ok, sizeof(int8_t), 0);
}

// cargar contexto
void op_load_context(t_list *valores, int fd, t_log *logger)
{
    uint32_t *pid_recv = list_get(valores, 0);
    uint32_t pid = *pid_recv;

    pthread_mutex_lock(&mutex_procesos);
    t_proceso_km *proc = search_process(pid);

    if (!proc)
    {
        pthread_mutex_unlock(&mutex_procesos);
        log_error(logger, "op_load_context: PID %u no encontrado", pid);
        int8_t err = RESP_ERR;
        send(fd, &err, sizeof(int8_t), 0);
        return;
    }

    // Serializar y enviar: registros + cantidad de segmentos + cada segmento
    int8_t ok = RESP_OK;
    send(fd, &ok, sizeof(int8_t), 0);

    // Registros
    send(fd, &proc->registros, sizeof(t_registros), 0);

    // Tabla de segmentos
    uint32_t cant_segs = list_size(proc->tabla_segmentos);
    send(fd, &cant_segs, sizeof(uint32_t), 0);
    for (int i = 0; i < (int)cant_segs; i++)
    {
        t_segmento *seg = list_get(proc->tabla_segmentos, i);
        send(fd, seg, sizeof(t_segmento), 0);
    }

    log_info(logger, "## PID: %u - Contexto enviado (PC=%u, %u segmentos)",
             pid, proc->registros.PC, cant_segs);

    pthread_mutex_unlock(&mutex_procesos);
}

// chequeo constante de desconexión de ms
void *monitor_desconexion_stick(void *arg)
{
    t_memory_stick *ms = (t_memory_stick *)arg;
    uint8_t byte_peek;

    while (true)
    {
        int ret = recv(ms->socket, &byte_peek, 1, MSG_PEEK); // bloqueante, no consume

        if (ret <= 0)
        {
            break; // 0 = el otro lado cerro prolijamente, <0 = error de socket (ej. conexion reseteada)
        }

        // ret > 0: hay datos pendientes (probablemente una respuesta que otro hilo
        // todavia no consumio, ej. leer_de_sticks). Sigue conectado; evitamos
        // volver a peekear en un loop apretado mientras esos bytes esperan.
        usleep(50 * 1000);
    }

    pthread_mutex_lock(&mutex_sticks);
    for (int i = 0; i < list_size(lista_memory_sticks); i++)
    {
        if (list_get(lista_memory_sticks, i) == ms)
        {
            list_remove(lista_memory_sticks, i);
            break;
        }
    }
    pthread_mutex_unlock(&mutex_sticks);

    pthread_mutex_lock(&mutex_bsod);
    bool ya_notificado = memoria_corrupta_notificada;
    memoria_corrupta_notificada = true;
    pthread_mutex_unlock(&mutex_bsod);

    if (!ya_notificado && ks_fd != -1)
    {
        int op = MEMORIA_CORRUPTA;
        send(ks_fd, &op, sizeof(int), 0);
    }

    close(ms->socket);
    free(ms);
    return NULL;
}

// NUEVO: avisa al KS que puede haber más memoria libre (nuevo stick, MEM_FREE, fin de proceso o fin de compactación)
void notificar_memoria_disponible(t_log *logger)
{
    if (ks_fd == -1)
        return;
    int op = GET_FREE_SPACE; // repurposed como opcode de aviso "hay más memoria", no como pedido sincrónico
    send(ks_fd, &op, sizeof(int), 0);
}

void *loop_operaciones(void *arg)
{
    t_args_ops *datos = (t_args_ops *)arg;
    int fd = datos->fd;
    t_log *logger = datos->logger;
    free(datos);

    while (true)
    {
        int op = recibir_operacion(fd);
        if (op == -1)
            break;

        t_list *valores = recibir_paquete(fd);

        switch ((op_code)op)
        {
        case CREAR_PROCESO:
            op_create_process(valores, fd, logger);
            break;
        case FETCH:
            op_get_instruction(valores, fd, logger);
            break;
        case GET_FREE_SPACE:
            op_get_free_space(fd);
            break;
        case CREAR_SEGMENTO:
            op_create_segment(valores, fd, logger);
            break;
        case ELIMINAR_SEGMENTO:
            op_delete_segment(valores, fd, logger);
            break;
        case FINALIZAR_PROCESO:
            op_end_process(valores, fd, logger);
            break;
        case GUARDAR_CONTEXTO:
            op_save_context(valores, fd, logger);
            break;
        case CARGAR_CONTEXTO:
            op_load_context(valores, fd, logger);
            break;
        case DESALOJO_CPUS_OK:
            sem_post(&sem_desalojo_cpus_ok);
            break;
        case LECTURA:
            op_read_mem(valores, fd, logger);
            break;
        case ESCRITURA:
            op_write_mem(valores, fd, logger);
            break;
        case SUSPENDER_PROCESO:
            op_suspend_process(valores, fd, logger);
            break;
        case DESSUSPENDER_PROCESO:
            op_unsuspend_process(valores, fd, logger);
            break;
        case CONSULTAR_MEMORY_STICKS:
            op_consultar_sticks(fd);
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

// asignar cliente
void despachar_cliente(int cliente_fd, t_log *logger)
{
    int8_t tipo_modulo;
    recv(cliente_fd, &tipo_modulo, sizeof(int8_t), MSG_WAITALL);

    int8_t ok = RESP_OK;

    switch (tipo_modulo)
    {

    case CPU:
    {
        int32_t id_cpu;
        recv(cliente_fd, &id_cpu, sizeof(int32_t), MSG_WAITALL);
        log_info(logger, "## CPU %d Conectada", id_cpu);
        send(cliente_fd, &ok, sizeof(int8_t), 0);

        t_args_ops *args = malloc(sizeof(t_args_ops));
        args->fd = cliente_fd;
        args->logger = logger;
        pthread_t hilo;
        pthread_create(&hilo, NULL, loop_operaciones, args);
        pthread_detach(hilo);
        break;
    }

    case KERNEL_SCHEDULER:
    {
        log_info(logger, "## Kernel Scheduler Conectado - FD del socket: %d", cliente_fd);
        send(cliente_fd, &ok, sizeof(int8_t), 0);

        if (ks_fd == -1)
        {
            ks_fd = cliente_fd;
        }
        else
        {
            ks_io_fd = cliente_fd;
        }

        t_args_ops *args = malloc(sizeof(t_args_ops));
        args->fd = cliente_fd;
        args->logger = logger;
        pthread_t hilo;
        pthread_create(&hilo, NULL, loop_operaciones, args);
        pthread_detach(hilo);
        break;
    }

    case MEMORY_STICK:
    {
        int32_t id;
        uint32_t tamanio;
        int32_t puerto_cpu;
        char ip_stick[16] = {0};
        recv(cliente_fd, &id, sizeof(int32_t), MSG_WAITALL);
        recv(cliente_fd, &tamanio, sizeof(uint32_t), MSG_WAITALL);
        recv(cliente_fd, &puerto_cpu, sizeof(int32_t), MSG_WAITALL);
        recv(cliente_fd, ip_stick, sizeof(ip_stick), MSG_WAITALL);

        pthread_mutex_lock(&mutex_sticks);
        t_memory_stick *ms = malloc(sizeof(t_memory_stick));
        ms->socket = cliente_fd;
        ms->id = id;
        ms->tamanio = tamanio;
        ms->base_global = 0;
        ms->puerto_cpu = puerto_cpu;
        strcpy(ms->ip, ip_stick);
        pthread_mutex_init(&ms->mutex_transaccion, NULL);
        if (!list_is_empty(lista_memory_sticks))
        {
            t_memory_stick *ultimo = list_get(lista_memory_sticks,
                                              list_size(lista_memory_sticks) - 1);
            ms->base_global = ultimo->base_global + ultimo->tamanio;
        }
        list_add(lista_memory_sticks, ms);
        uint32_t nuevo_hueco_base = ms->base_global;
        uint32_t nuevo_hueco_tam = ms->tamanio;
        pthread_mutex_unlock(&mutex_sticks);

        // Agregar la memoria nueva y consolidarla con un hueco adyacente.
        pthread_mutex_lock(&mutex_huecos);

        t_hueco *hueco_adyacente = NULL;

        for (int i = 0; i < list_size(lista_huecos); i++)
        {
            t_hueco *hueco = list_get(lista_huecos, i);

            if (hueco->base + hueco->tamanio == nuevo_hueco_base)
            {
                hueco_adyacente = hueco;
                break;
            }
        }

        if (hueco_adyacente != NULL)
        {
            hueco_adyacente->tamanio += nuevo_hueco_tam;
        }
        else
        {
            t_hueco *nuevo_hueco = malloc(sizeof(t_hueco));
            nuevo_hueco->base = nuevo_hueco_base;
            nuevo_hueco->tamanio = nuevo_hueco_tam;
            list_add(lista_huecos, nuevo_hueco);
        }

        pthread_mutex_unlock(&mutex_huecos);

        log_info(logger, "## Memory Stick de %u bytes Conectada", tamanio);
        send(cliente_fd, &ok, sizeof(int8_t), 0);

        pthread_t hilo_monitor_stick;
        pthread_create(&hilo_monitor_stick, NULL, monitor_desconexion_stick, ms);
        pthread_detach(hilo_monitor_stick);

        // notifica al ks que hay más memoria disponible
        notificar_memoria_disponible(logger);
        break;
    }

    case SWAP:
    {
        uint32_t block_size, swap_size;
        recv(cliente_fd, &block_size, sizeof(uint32_t), MSG_WAITALL);
        recv(cliente_fd, &swap_size, sizeof(uint32_t), MSG_WAITALL);
        log_info(logger, "## SWAP conectado - Block size: %u - Swap size: %u",
                 block_size, swap_size);
        send(cliente_fd, &ok, sizeof(int8_t), 0);

        // NUEVO: guardar la conexión y armar la lista de bloques libres
        swap_conn_fd = cliente_fd;
        swap_block_size_km = block_size;
        swap_total_size_km = swap_size;

        pthread_mutex_lock(&mutex_bloques_swap);
        lista_bloques_libres_swap = list_create();
        uint32_t cantidad_bloques = swap_size / block_size;
        for (uint32_t i = 0; i < cantidad_bloques; i++)
        {
            uint32_t *idx = malloc(sizeof(uint32_t));
            *idx = i;
            list_add(lista_bloques_libres_swap, idx);
        }
        pthread_mutex_unlock(&mutex_bloques_swap);
        break;
    }

    case IO:
    {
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

    if (argc < 2)
    {
        log_error(logger, "Uso: %s [Archivo Config]", argv[0]);
        return 1;
    }

    t_config *config = iniciar_config(argv[1]);

    char *puertokm_sv = config_get_string_value(config, "PUERTOKM_SV");
    scripts_basepath = config_get_string_value(config, "SCRIPTS_BASEPATH");
    instruction_delay_ms = (uint32_t)config_get_int_value(config, "INSTRUCTION_DELAY");
    compaction_delay_ms = (uint32_t)config_get_int_value(config, "COMPACTION_DELAY");
    segment_max_size = (uint32_t)config_get_int_value(config, "SEGMENT_MAX_SIZE");

    char *strategy_str = config_get_string_value(config, "ALLOCATION_STRATEGY");
    alloc_strategy = (strcmp(strategy_str, "BEST") == 0) ? ALLOC_BEST_FIT : ALLOC_WORST_FIT;

    lista_procesos = list_create();
    lista_huecos = list_create();
    lista_memory_sticks = list_create();
    sem_init(&sem_desalojo_cpus_ok, 0, 0);

    int server_fd = iniciar_servidor(logger, puertokm_sv);

    while (true)
    {
        int cliente_fd = esperar_cliente(logger, server_fd);
        if (cliente_fd == -1)
            continue;

        despachar_cliente(cliente_fd, logger);
    }

    close(server_fd);
    list_destroy_and_destroy_elements(lista_procesos, (void *)free_process);
    config_destroy(config);
    log_destroy(logger);
    return 0;
}