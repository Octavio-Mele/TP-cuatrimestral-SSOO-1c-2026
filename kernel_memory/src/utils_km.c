#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <commons/log.h>
#include "utils_km.h"
#include <utils/utils.h>

extern t_list *lista_huecos;
extern t_list *lista_memory_sticks;
extern t_alloc_strategy alloc_strategy;
extern uint32_t segment_max_size;
extern pthread_mutex_t mutex_sticks;

char **load_instructions(char *path)
{
    FILE *archivo = fopen(path, "r");
    if (!archivo)
        return NULL;

    char **instrucciones = malloc(sizeof(char *) * 256);
    char linea[1024];
    int i = 0;

    while (fgets(linea, sizeof(linea), archivo))
    {
        linea[strcspn(linea, "\n")] = '\0';
        instrucciones[i] = strdup(linea);
        i++;
    }

    instrucciones[i] = NULL; // marcar el final del array
    fclose(archivo);
    return instrucciones;
}

void liberar_instrucciones(char **instrucciones)
{
    if (!instrucciones)
        return;
    for (int i = 0; instrucciones[i] != NULL; i++)
        free(instrucciones[i]);
    free(instrucciones);
}

// devuelve un puntero al hueco elegido.
t_hueco *buscar_hueco(uint32_t tamanio)
{
    t_hueco *elegido = NULL;

    for (int i = 0; i < list_size(lista_huecos); i++)
    {
        t_hueco *h = list_get(lista_huecos, i);

        if (h->tamanio < tamanio)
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

    return elegido;
}

// fisiona para evitar fragmentación los huecos

static int comparar_huecos_por_base(void *a, void *b)
{
    return (int)((t_hueco *)a)->base - (int)((t_hueco *)b)->base;
}

void fusionar_huecos(void)
{
    list_sort(lista_huecos, comparar_huecos_por_base);

    int i = 0;
    while (i < list_size(lista_huecos) - 1)
    {
        t_hueco *actual = list_get(lista_huecos, i);
        t_hueco *siguiente = list_get(lista_huecos, i + 1);

        if (actual->base + actual->tamanio == siguiente->base)
        {
            actual->tamanio += siguiente->tamanio;
            list_remove(lista_huecos, i + 1);
            free(siguiente);
        }
        else
        {
            i++;
        }
    }
}

// liberación de un segmento, agrega su espacio como hueco

void liberar_segmento_en_huecos(uint32_t base, uint32_t tamanio)
{
    t_hueco *nuevo = malloc(sizeof(t_hueco));
    nuevo->base = base;
    nuevo->tamanio = tamanio;
    list_add(lista_huecos, nuevo);
    fusionar_huecos();
}

// traduce dir logica a fisica
uint32_t traducir_direccion(t_proceso_km *proc, uint32_t dir_logica, uint32_t tamanio_acceso)
{
    uint32_t num_seg = dir_logica / segment_max_size;
    uint32_t desp = dir_logica % segment_max_size;

    // busca el segmento con ese ID en la tabla del proceso
    t_segmento *seg = NULL;
    for (int i = 0; i < list_size(proc->tabla_segmentos); i++)
    {
        t_segmento *s = list_get(proc->tabla_segmentos, i);
        if (s->id_segmento == num_seg)
        {
            seg = s;
            break;
        }
    }

    if (!seg)
        return UINT32_MAX;

    // verifica que el acceso no desborde el segmento
    if (desp + tamanio_acceso > seg->limite)
        return UINT32_MAX;

    return seg->base + desp;
}

// devuelve el stick que tiene la dirección fisica dada
t_memory_stick *stick_para_dir(uint32_t dir_fisica_global)
{
    pthread_mutex_lock(&mutex_sticks);

    t_memory_stick *encontrado = NULL;
    for (int i = 0; i < list_size(lista_memory_sticks); i++)
    {
        t_memory_stick *ms = list_get(lista_memory_sticks, i);
        if (dir_fisica_global >= ms->base_global &&
            dir_fisica_global < ms->base_global + ms->tamanio)
        {
            encontrado = ms;
            break;
        }
    }

    pthread_mutex_unlock(&mutex_sticks);
    return encontrado;
}

// dirección local dentro del stick para una dirección física global.
uint32_t dir_en_stick(t_memory_stick *ms, uint32_t dir_fisica_global)
{
    return dir_fisica_global - ms->base_global;
}

// lectura desde sticks
uint8_t *leer_de_sticks(uint32_t dir_fisica_global, uint32_t tamanio, t_log *logger)
{
    uint8_t *resultado = malloc(tamanio);
    uint32_t leido_total = 0;
    uint32_t dir_actual = dir_fisica_global;

    while (leido_total < tamanio)
    {
        t_memory_stick *ms = stick_para_dir(dir_actual);
        if (!ms)
        {
            free(resultado);
            return NULL;
        }

        uint32_t dir_local = dir_en_stick(ms, dir_actual);
        uint32_t espacio_en_ms = ms->tamanio - dir_local;
        uint32_t a_leer = tamanio - leido_total;
        if (a_leer > espacio_en_ms)
            a_leer = espacio_en_ms;

        pthread_mutex_lock(&ms->mutex_transaccion);
        t_paquete *pkt = crear_paquete(LECTURA);
        agregar_a_paquete(pkt, &dir_local, sizeof(uint32_t));
        uint32_t tam = a_leer;
        agregar_a_paquete(pkt, &tam, sizeof(uint32_t));

        enviar_paquete(pkt, ms->socket);
        eliminar_paquete(pkt);

        recibir_operacion(ms->socket);
        t_list *resp = recibir_paquete(ms->socket);
        void *datos = list_get(resp, 0);

        memcpy(resultado + leido_total, datos, a_leer);
        list_destroy_and_destroy_elements(resp, free);
        pthread_mutex_unlock(&ms->mutex_transaccion);

        log_info(logger, "## Lectura en Memory Stick %u - Dir. Local: %u - Tamaño: %u",
                 ms->id, dir_local, a_leer);

        leido_total += a_leer;
        dir_actual += a_leer;
    }

    return resultado;
}

// escritura en sticks
int escribir_en_sticks(uint32_t dir_fisica_global, uint8_t *data, uint32_t tamanio, t_log *logger)
{
    uint32_t escrito_total = 0;
    uint32_t dir_actual = dir_fisica_global;

    while (escrito_total < tamanio)
    {
        t_memory_stick *ms = stick_para_dir(dir_actual);
        if (!ms)
            return -1;

        uint32_t dir_local = dir_en_stick(ms, dir_actual);
        uint32_t espacio_en_ms = ms->tamanio - dir_local;
        uint32_t a_escribir = tamanio - escrito_total;
        if (a_escribir > espacio_en_ms)
            a_escribir = espacio_en_ms;

        pthread_mutex_lock(&ms->mutex_transaccion);

        t_paquete *pkt = crear_paquete(ESCRITURA);
        agregar_a_paquete(pkt, &dir_local, sizeof(uint32_t));
        uint32_t tam = a_escribir;
        agregar_a_paquete(pkt, &tam, sizeof(uint32_t));
        agregar_a_paquete(pkt, data + escrito_total, a_escribir);

        enviar_paquete(pkt, ms->socket);
        eliminar_paquete(pkt);
        int32_t conf = recibir_operacion(ms->socket); // Memory Stick manda la confirmación como opcode ESCRITURA, no como paquete
        pthread_mutex_unlock(&ms->mutex_transaccion);

        log_info(logger, "## Escritura en Memory Stick %u - Dir. Local: %u - Tamaño: %u",
                 ms->id, dir_local, a_escribir);

        escrito_total += a_escribir;
        dir_actual += a_escribir;
    }

    return 0;
}