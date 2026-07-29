#ifndef UTILS_CPU_H_
#define UTILS_CPU_H_

#include <utils/utils.h>
#include <commons/string.h>

// Estructura para interpretar cada segmento enviado en la lista
typedef struct {
    uint32_t id;
    uint32_t base;
    uint32_t limite;
} t_segmento;


// Prototipos de funciones del ciclo de instrucción y registros
t_instrucciones filtrar_instruccion(char*);
char* recibir_instruccion(int);
char* solicitar_instruccion(int, uint32_t , uint32_t);
void ejecutar_proceso(int, int, t_list**, int32_t, t_registros*, uint32_t, uint32_t, t_list*, t_log*);
uint32_t obtener_valor_registro(t_registros*, char* );
int obtener_tamanio_registro(char*);
void asignar_valor_registro(t_registros* , char*, uint32_t );
void devolver_contexto_al_kernel(int , uint32_t , t_registros*, int8_t , uint32_t, uint32_t );
void devolver_contexto_con_string_al_kernel(int socket_kernel, uint32_t pid, t_registros* registros, int8_t motivo, char* string_extra);
void devolver_contexto_init_proc_al_kernel(int socket_kernel, uint32_t pid, t_registros* registros, char* archivo, uint32_t prioridad);
void solicitar_contexto_memoria(int socket_memoria, uint32_t pid, t_list* tabla_segmentos, t_log* logger);
t_list* pedir_lista_sticks(int socket_km);
int obtener_socket_stick(int socket_km, uint32_t dir_fisica_global, t_list **conexiones_cacheadas,
    int32_t id_cpu,
    uint32_t *dir_local,
    uint32_t *bytes_disponibles,
    t_log *logger
);

bool leer_memoria_fisica( //dejarlindo
    int socket_km,
    t_list **conexiones_cacheadas,
    int32_t id_cpu,
    uint32_t dir_fisica_global,
    uint32_t tamanio,
    void *destino,
    t_log *logger
);

t_segmento *buscar_segmento_por_id(
    t_list *tabla_segmentos,
    uint32_t id_segmento);

bool escribir_memoria_fisica(
    int socket_km,
    t_list **conexiones_cacheadas,
    int32_t id_cpu,
    uint32_t dir_fisica_global,
    uint32_t tamanio,
    const void *origen,
    t_log *logger
);
#endif

