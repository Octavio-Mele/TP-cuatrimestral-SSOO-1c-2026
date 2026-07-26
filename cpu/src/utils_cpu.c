#include "utils_cpu.h"
typedef struct
{
    uint32_t id;
    int socket;
} t_stick_conexion;

t_list *pedir_lista_sticks(int socket_km)
{
    int op = CONSULTAR_MEMORY_STICKS;
    send(socket_km, &op, sizeof(int), 0);

    t_list *paquete_recibido = recibir_paquete(socket_km);
    uint32_t *cantidad = list_get(paquete_recibido, 0);
    t_list *sticks = list_create();

    for (uint32_t i = 0; i < *cantidad; i++)
    {
        t_stick_info *info = list_get(paquete_recibido, i + 1);
        t_stick_info *copia = malloc(sizeof(t_stick_info));
        memcpy(copia, info, sizeof(t_stick_info));
        list_add(sticks, copia);
    }

    list_destroy_and_destroy_elements(paquete_recibido, free);
    return sticks;
}

int obtener_socket_stick(int socket_km, uint32_t dir_fisica, t_list **conexiones_cacheadas, int32_t id_cpu, t_log *logger)
{
    t_list *sticks = pedir_lista_sticks(socket_km);

    t_stick_info *elegido = NULL;
    for (int i = 0; i < list_size(sticks); i++)
    {
        t_stick_info *s = list_get(sticks, i);
        if (dir_fisica >= s->base_global && dir_fisica < s->base_global + s->tamanio)
        {
            elegido = s;
            break;
        }
    }

    if (elegido == NULL)
    {
        log_error(logger, "No se encontró Memory Stick para la dirección física %u", dir_fisica);
        list_destroy_and_destroy_elements(sticks, free);
        return -1;
    }

    for (int i = 0; i < list_size(*conexiones_cacheadas); i++)
    {
        t_stick_conexion *c = list_get(*conexiones_cacheadas, i);
        if (c->id == elegido->id)
        {
            int socket_encontrado = c->socket;
            list_destroy_and_destroy_elements(sticks, free);
            return socket_encontrado;
        }
    }

    char puerto_str[16];
    sprintf(puerto_str, "%d", elegido->puerto_cpu);
    int nuevo_socket = crear_conexion(elegido->ip, puerto_str);

    int8_t tipo = CPU;
    int8_t resp;
    send(nuevo_socket, &tipo, sizeof(int8_t), 0);
    send(nuevo_socket, &id_cpu, sizeof(int32_t), 0);
    recv(nuevo_socket, &resp, sizeof(int8_t), MSG_WAITALL);

    t_stick_conexion *nueva = malloc(sizeof(t_stick_conexion));
    nueva->id = elegido->id;
    nueva->socket = nuevo_socket;
    list_add(*conexiones_cacheadas, nueva);

    list_destroy_and_destroy_elements(sticks, free);
    return nuevo_socket;
}
//------------------- Ciclo de Instrucción de la CPU -------------------//
void ejecutar_proceso(int socket_memoria, int socket_kernel, t_list **conexiones_sticks, int32_t id_cpu, t_registros *registros, uint32_t pid, uint32_t tam_max_segmento, t_list *tabla_segmentos, t_log *logger)
{
    bool esta_activo = true;
    while (esta_activo)
    {
        //--------------- CHECK INTERRUPT ---------------//
        int hay_interrupcion = 0;
        int bytes_peek = recv(socket_kernel, &hay_interrupcion, sizeof(int), MSG_DONTWAIT | MSG_PEEK);
        if (bytes_peek > 0)
        {
            recv(socket_kernel, &hay_interrupcion, sizeof(int), MSG_WAITALL); // consumir de verdad
            log_info(logger, "## Interrupción recibida");
            devolver_contexto_al_kernel(socket_kernel, pid, registros, DESALOJO_FIN_QUANTUM, 0, 0);
            esta_activo = false;
            break;
        }
        //--------------- FETCH ---------------//
        char *instruccion = solicitar_instruccion(socket_memoria, pid, registros->PC); // no anda pq falta memoria
        log_info(logger, "## PID: %u - FETCH - Program Counter: %u", pid, registros->PC);
        //--------------- DECODE ---------------//
        // Separar la instrucción en los distintos parámetros
        char **tokens = string_split(instruccion, " ");
        // Pasar el nombre de la instrucción al enum de instrucciones
        t_instrucciones nombre_instruccion = filtrar_instruccion(tokens[0]);
        //--------------- EXECUTE ---------------//
        bool salto_realizado = false;
        switch (nombre_instruccion)
        {
        case SET:
            log_info(logger, "## PID: %u - Ejecutando: SET - %s %s", pid, tokens[1], tokens[2]);
            asignar_valor_registro(registros, tokens[1], (uint32_t)atoi(tokens[2]));
            break;

        case SUM:
        {
            log_info(logger, "## PID: %u - Ejecutando: SUM - %s %s", pid, tokens[1], tokens[2]);
            uint32_t var_sum1 = obtener_valor_registro(registros, tokens[1]);
            uint32_t var_sum2 = obtener_valor_registro(registros, tokens[2]);
            asignar_valor_registro(registros, tokens[1], var_sum1 + var_sum2);
        }
        break;

        case SUB:
        {
            log_info(logger, "## PID: %u - Ejecutando: SUB - %s %s", pid, tokens[1], tokens[2]);
            uint32_t var_sub1 = obtener_valor_registro(registros, tokens[1]);
            uint32_t var_sub2 = obtener_valor_registro(registros, tokens[2]);
            asignar_valor_registro(registros, tokens[1], var_sub1 - var_sub2);
        }
        break;

        case JNZ:
            log_info(logger, "## PID: %u - Ejecutando: JNZ - %s %s", pid, tokens[1], tokens[2]);
            if (obtener_valor_registro(registros, tokens[1]) != 0)
            {
                registros->PC = (uint32_t)atoi(tokens[2]);
                salto_realizado = true;
            }
            break;

        case SLEEP:
            log_info(logger, "## PID: %u - Ejecutando: SLEEP - %s", pid, tokens[1]);
            registros->PC++; // avanzamos el registro de PC para enviar el contexto actualizado al Kernel
            // Convertimos el tiempo que viene de tokens[1] a número
            uint32_t tiempo_sleep = (uint32_t)atoi(tokens[1]);
            // Envíamos el contexto con motivo SLEEP
            devolver_contexto_al_kernel(socket_kernel, pid, registros, DESALOJO_SLEEP, 0, tiempo_sleep);
            esta_activo = false; // Salimos del ciclo de instrucción
            break;

        case STDIN:
            uint32_t dir_logica_stdin = obtener_valor_registro(registros, tokens[1]);
            uint32_t tamanio_stdin = obtener_valor_registro(registros, tokens[2]);
            log_info(logger, "## PID: %u - Ejecutando: STDIN - %s %s", pid, tokens[1], tokens[2]);
            registros->PC++;
            devolver_contexto_al_kernel(socket_kernel, pid, registros, DESALOJO_STDIN, dir_logica_stdin, tamanio_stdin);
            esta_activo = false;
            break;

        case STDOUT:
            uint32_t dir_logica_stdout = obtener_valor_registro(registros, tokens[1]);
            uint32_t tamanio_stdout = obtener_valor_registro(registros, tokens[2]);
            log_info(logger, "## PID: %u - Ejecutando: STDOUT - %s %s", pid, tokens[1], tokens[2]);
            registros->PC++;
            devolver_contexto_al_kernel(socket_kernel, pid, registros, DESALOJO_STDOUT, dir_logica_stdout, tamanio_stdout);
            esta_activo = false;
            break;

        case MOV_IN: // MOV_IN Registro Dirección_Lógica
        {
            log_info(logger, "## PID: %u - Ejecutando: MOV_IN - %s %s", pid, tokens[1], tokens[2]);
            uint32_t dir_logica = (uint32_t)atoi(tokens[2]);
            int tamanio_a_leer = obtener_tamanio_registro(tokens[1]);

            // MMU: Traducción matemática usando la variable de configuración
            uint32_t num_segmento = dir_logica / tam_max_segmento;
            uint32_t desplazamiento = dir_logica % tam_max_segmento;

            // Validación contra la tabla de segmentos del proceso
            t_segmento *seg = list_get(tabla_segmentos, num_segmento);
            if (seg == NULL || (desplazamiento + tamanio_a_leer) > seg->limite)
            {
                log_error(logger, "## PID: %u - Error: Segmentation Fault (Segmento: %u, Offset: %u)", pid, num_segmento, desplazamiento);
                registros->PC++; // Incrementamos por consistencia antes de desalojar
                devolver_contexto_al_kernel(socket_kernel, pid, registros, DESALOJO_SEG_FAULT, 0, 0);
                esta_activo = false;
                break;
            }

            uint32_t dir_fisica = seg->base + desplazamiento;
            int socket_ms = obtener_socket_stick(socket_memoria, dir_fisica, conexiones_sticks, id_cpu, logger);
            if (socket_ms == -1)
            {
                esta_activo = false;
                break;
            }

            // Solicitud de lectura al Memory Stick mediante paquete estructurado
            t_paquete *paq_lectura = crear_paquete(LECTURA);
            agregar_a_paquete(paq_lectura, &dir_fisica, sizeof(uint32_t));
            agregar_a_paquete(paq_lectura, &tamanio_a_leer, sizeof(int));
            enviar_paquete(paq_lectura, socket_ms);
            eliminar_paquete(paq_lectura);

            // Recepción de la respuesta del Memory Stick
            int cod_resp = recibir_operacion(socket_ms); // código de operación de vuelta
            if (cod_resp == -1)
            {
                log_error(logger, "## PID: %u - Se perdió la conexión con Memory Stick durante MOV_IN", pid);
                esta_activo = false;
                break;
            }
            t_list *resp = recibir_paquete(socket_ms);

            // Asignamos el valor leído al registro destino dependiendo de su tamaño
            if (tamanio_a_leer == 1)
            {
                uint8_t *valor_8 = list_get(resp, 0);
                asignar_valor_registro(registros, tokens[1], *valor_8);
                log_info(logger, "## PID: %u - MOV_IN exitoso. Leído: %u desde la DF: %u", pid, *valor_8, dir_fisica);
            }
            else
            {
                uint32_t *valor_32 = list_get(resp, 0);
                asignar_valor_registro(registros, tokens[1], *valor_32);
                log_info(logger, "## PID: %u - MOV_IN exitoso. Leído: %u desde la DF: %u", pid, *valor_32, dir_fisica);
            }
            list_destroy_and_destroy_elements(resp, free);
        }
        break;

        case MOV_OUT: // MOV_OUT Dirección_Lógica Registro
        {
            log_info(logger, "## PID: %u - Ejecutando: MOV_OUT - %s %s", pid, tokens[1], tokens[2]);
            uint32_t dir_logica = (uint32_t)atoi(tokens[1]);
            uint32_t valor_registro = obtener_valor_registro(registros, tokens[2]);
            int tamanio_a_escribir = obtener_tamanio_registro(tokens[2]);

            uint32_t num_segmento = dir_logica / tam_max_segmento;
            uint32_t desplazamiento = dir_logica % tam_max_segmento;

            // Validación contra la tabla de segmentos del proceso
            t_segmento *seg = list_get(tabla_segmentos, num_segmento);
            if (seg == NULL || (desplazamiento + tamanio_a_escribir) > seg->limite)
            {
                log_error(logger, "## PID: %u - Error: Segmentation Fault (Segmento: %u, Offset: %u)", pid, num_segmento, desplazamiento);
                registros->PC++;
                devolver_contexto_al_kernel(socket_kernel, pid, registros, DESALOJO_SEG_FAULT, 0, 0);
                esta_activo = false;
                break;
            }

            uint32_t dir_fisica = seg->base + desplazamiento;
            int socket_ms = obtener_socket_stick(socket_memoria, dir_fisica, conexiones_sticks, id_cpu, logger);
            if (socket_ms == -1)
            {
                esta_activo = false;
                break;
            }

            // Armamos el paquete estructurado para escribir en el Memory Stick
            t_paquete *paq_escritura = crear_paquete(ESCRITURA);
            agregar_a_paquete(paq_escritura, &dir_fisica, sizeof(uint32_t));
            agregar_a_paquete(paq_escritura, &tamanio_a_escribir, sizeof(int));
            agregar_a_paquete(paq_escritura, &valor_registro, tamanio_a_escribir);
            enviar_paquete(paq_escritura, socket_ms);
            eliminar_paquete(paq_escritura);

            // Esperamos el OK (código de operación de confirmación) de la memoria
            int confirmacion = recibir_operacion(socket_ms);
            if (confirmacion >= 0)
            {
                log_info(logger, "## PID: %u - MOV_OUT exitoso. Escrito valor: %u en la DF: %u", pid, valor_registro, dir_fisica);
            }
        }
        break;

        case NOOP:
            log_info(logger, "## PID: %u - Ejecutando: NOOP", pid);
            break;

        case COPY_MEM:
        {
            log_info(logger, "## PID: %u - Ejecutando: COPY_MEM - %s", pid, tokens[1]);
            uint32_t tamanio_copia = obtener_valor_registro(registros, tokens[1]);

            uint32_t num_seg_si = registros->SI / tam_max_segmento;
            uint32_t desp_si = registros->SI % tam_max_segmento;
            t_segmento *seg_si = list_get(tabla_segmentos, num_seg_si);

            uint32_t num_seg_di = registros->DI / tam_max_segmento;
            uint32_t desp_di = registros->DI % tam_max_segmento;
            t_segmento *seg_di = list_get(tabla_segmentos, num_seg_di);

            if (seg_si == NULL || (desp_si + tamanio_copia) > seg_si->limite ||
                seg_di == NULL || (desp_di + tamanio_copia) > seg_di->limite)
            {
                log_error(logger, "## PID: %u - Error: Segmentation Fault (COPY_MEM)", pid);
                registros->PC++;
                devolver_contexto_al_kernel(socket_kernel, pid, registros, DESALOJO_SEG_FAULT, 0, 0);
                esta_activo = false;
                break;
            }

            uint32_t dir_fisica_origen = seg_si->base + desp_si;
            uint32_t dir_fisica_destino = seg_di->base + desp_di;

            // NUEVO: origen y destino pueden estar en Memory Sticks distintos
            int socket_origen = obtener_socket_stick(socket_memoria, dir_fisica_origen, conexiones_sticks, id_cpu, logger);
            int socket_destino = obtener_socket_stick(socket_memoria, dir_fisica_destino, conexiones_sticks, id_cpu, logger);
            if (socket_origen == -1 || socket_destino == -1)
            {
                esta_activo = false;
                break;
            }

            t_paquete *paq_lectura = crear_paquete(LECTURA);
            agregar_a_paquete(paq_lectura, &dir_fisica_origen, sizeof(uint32_t));
            agregar_a_paquete(paq_lectura, &tamanio_copia, sizeof(int));
            enviar_paquete(paq_lectura, socket_origen);
            eliminar_paquete(paq_lectura);

            recibir_operacion(socket_origen);
            t_list *datos_leidos = recibir_paquete(socket_origen);
            void *buffer_copia = list_get(datos_leidos, 0);

            t_paquete *paq_escritura = crear_paquete(ESCRITURA);
            agregar_a_paquete(paq_escritura, &dir_fisica_destino, sizeof(uint32_t));
            agregar_a_paquete(paq_escritura, &tamanio_copia, sizeof(int));
            agregar_a_paquete(paq_escritura, buffer_copia, tamanio_copia);
            enviar_paquete(paq_escritura, socket_destino);
            eliminar_paquete(paq_escritura);
            recibir_operacion(socket_destino);

            list_destroy_and_destroy_elements(datos_leidos, free);
            log_info(logger, "## PID: %u - COPY_MEM exitoso. %u bytes de DF %u a DF %u", pid, tamanio_copia, dir_fisica_origen, dir_fisica_destino);
        }
        break;

        case MUTEX_CREATE:
            log_info(logger, "## PID: %u - Ejecutando: MUTEX_CREATE - %s", pid, tokens[1]);
            registros->PC++;
            devolver_contexto_con_string_al_kernel(socket_kernel, pid, registros, DESALOJO_MUTEX_CREATE, tokens[1]);
            esta_activo = false;
            break;

        case MUTEX_LOCK:
            log_info(logger, "## PID: %u - Ejecutando: MUTEX_LOCK - %s", pid, tokens[1]);
            registros->PC++;
            devolver_contexto_con_string_al_kernel(socket_kernel, pid, registros, DESALOJO_MUTEX_LOCK, tokens[1]);
            esta_activo = false;
            break;

        case MUTEX_UNLOCK:
            log_info(logger, "## PID: %u - Ejecutando: MUTEX_UNLOCK - %s", pid, tokens[1]);
            registros->PC++;
            devolver_contexto_con_string_al_kernel(socket_kernel, pid, registros, DESALOJO_MUTEX_UNLOCK, tokens[1]);
            esta_activo = false;
            break;

        case MEM_ALLOC:
        {
            log_info(logger, "## PID: %u - Ejecutando: MEM_ALLOC - %s %s", pid, tokens[1], tokens[2]);
            uint32_t id_segmento = (uint32_t)atoi(tokens[1]);
            uint32_t tamanio_segmento = (uint32_t)atoi(tokens[2]);
            registros->PC++;
            devolver_contexto_al_kernel(socket_kernel, pid, registros, DESALOJO_MEM_ALLOC, id_segmento, tamanio_segmento);
            esta_activo = false;
        }
        break;

        case MEM_FREE:
        {
            log_info(logger, "## PID: %u - Ejecutando: MEM_FREE - %s", pid, tokens[1]);
            uint32_t id_segmento = (uint32_t)atoi(tokens[1]);
            registros->PC++;
            devolver_contexto_al_kernel(socket_kernel, pid, registros, DESALOJO_MEM_FREE, id_segmento, 0);
            esta_activo = false;
        }
        break;

        case INIT_PROC:
            log_info(logger, "## PID: %u - Ejecutando: INIT_PROC - %s %s", pid, tokens[1], tokens[2]);
            registros->PC++;
            devolver_contexto_init_proc_al_kernel(socket_kernel, pid, registros, tokens[1], (uint32_t)atoi(tokens[2]));
            esta_activo = false;
            break;

        case EXIT:
            log_info(logger, "## PID: %u - Ejecutando: EXIT", pid);
            registros->PC++; // aunque el proceso termina, lo incrementamos por consistencia
            // Enviamos el contexto con motivo EXIT (parámetro extra en 0)
            devolver_contexto_al_kernel(socket_kernel, pid, registros, DESALOJO_EXIT, 0, 0);
            esta_activo = false;
            break;

        default:
            log_error(logger, "Instrucción no reconocida.");
            esta_activo = false;
            break;
        }
        //--------------- FIN DEL CICLO ---------------//
        if (!salto_realizado && esta_activo)
        {
            registros->PC++;
        }
        // Limpieza de memoria de la instrucción actual
        free(instruccion);
        string_array_destroy(tokens);
    }
}

//-------------------Filtro de instrucciones---------------------//
t_instrucciones filtrar_instruccion(char *texto_instruccion)
{
    if (strcmp(texto_instruccion, "SET") == 0)
        return SET;
    if (strcmp(texto_instruccion, "SUM") == 0)
        return SUM;
    if (strcmp(texto_instruccion, "SUB") == 0)
        return SUB;
    if (strcmp(texto_instruccion, "JNZ") == 0)
        return JNZ;
    if (strcmp(texto_instruccion, "SLEEP") == 0)
        return SLEEP;
    if (strcmp(texto_instruccion, "STDIN") == 0)
        return STDIN;
    if (strcmp(texto_instruccion, "STDOUT") == 0)
        return STDOUT;
    if (strcmp(texto_instruccion, "MOV_IN") == 0)
        return MOV_IN;
    if (strcmp(texto_instruccion, "MOV_OUT") == 0)
        return MOV_OUT;
    if (strcmp(texto_instruccion, "EXIT") == 0)
        return EXIT;
    if (strcmp(texto_instruccion, "NOOP") == 0)
        return NOOP;
    if (strcmp(texto_instruccion, "COPY_MEM") == 0)
        return COPY_MEM;
    if (strcmp(texto_instruccion, "MUTEX_CREATE") == 0)
        return MUTEX_CREATE;
    if (strcmp(texto_instruccion, "MUTEX_LOCK") == 0)
        return MUTEX_LOCK;
    if (strcmp(texto_instruccion, "MUTEX_UNLOCK") == 0)
        return MUTEX_UNLOCK;
    if (strcmp(texto_instruccion, "MEM_ALLOC") == 0)
        return MEM_ALLOC;
    if (strcmp(texto_instruccion, "MEM_FREE") == 0)
        return MEM_FREE;
    if (strcmp(texto_instruccion, "INIT_PROC") == 0)
        return INIT_PROC;
    return UNKNOWN;
}

//---------------Función de solicitud de instrucciones---------------------//
char *solicitar_instruccion(int socket_memoria, uint32_t pid, uint32_t PC)
{
    // Creación de paquete con código FETCH
    t_paquete *paquete = crear_paquete(FETCH);

    // Agregado de PID y registro PC
    agregar_a_paquete(paquete, &pid, sizeof(uint32_t));
    agregar_a_paquete(paquete, &PC, sizeof(uint32_t));

    // Envío y liberación de memoria
    enviar_paquete(paquete, socket_memoria);
    eliminar_paquete(paquete);

    // Recepción de la respuesta
    char *instruccion = recibir_instruccion(socket_memoria);
    return instruccion;
}

//----------------Función de recepción de instrucciones---------------------//
char *recibir_instruccion(int socket_memoria)
{
    // El Kernel Memory debería enviar primero un entero de 32 bits con la longitud y luego el texto.

    // Recibir tamaño de instrucción
    // MSG_WAITALL asegura que recibimos los 4 bytes del uint32_t
    uint32_t tamanio;
    int bytes_recibidos = recv(socket_memoria, &tamanio, sizeof(uint32_t), MSG_WAITALL);
    if (bytes_recibidos <= 0)
    {
        return NULL;
    }

    // Reserva de memoria para el texto
    char *buffer = malloc(tamanio + 1);
    if (buffer == NULL)
    {
        return NULL;
    }

    // Recibir el texto
    recv(socket_memoria, buffer, tamanio, MSG_WAITALL);
    buffer[tamanio] = '\0';
    return buffer;
}

//----------------Funciones referentes a los registros---------------------//
int obtener_tamanio_registro(char *nombre_registro)
{
    if (strcmp(nombre_registro, "AX") == 0 || strcmp(nombre_registro, "BX") == 0 ||
        strcmp(nombre_registro, "CX") == 0 || strcmp(nombre_registro, "DX") == 0)
    {
        return sizeof(uint8_t);
    }
    // Todos los demás registros (PC, EAX, EBX, ECX, EDX, SI, DI) son de 32 bits
    return sizeof(uint32_t);
}

uint32_t obtener_valor_registro(t_registros *registros, char *nombre_registro)
{

    // Registros de 8 bits (Casteamos a uint32_t para que la función sea uniforme)
    if (strcmp(nombre_registro, "AX") == 0)
        return (uint32_t)registros->AX;
    if (strcmp(nombre_registro, "BX") == 0)
        return (uint32_t)registros->BX;
    if (strcmp(nombre_registro, "CX") == 0)
        return (uint32_t)registros->CX;
    if (strcmp(nombre_registro, "DX") == 0)
        return (uint32_t)registros->DX;

    // Registros de 32 bits
    if (strcmp(nombre_registro, "EAX") == 0)
        return registros->EAX;
    if (strcmp(nombre_registro, "EBX") == 0)
        return registros->EBX;
    if (strcmp(nombre_registro, "ECX") == 0)
        return registros->ECX;
    if (strcmp(nombre_registro, "EDX") == 0)
        return registros->EDX;
    if (strcmp(nombre_registro, "SI") == 0)
        return registros->SI;
    if (strcmp(nombre_registro, "DI") == 0)
        return registros->DI;
    if (strcmp(nombre_registro, "PC") == 0)
        return registros->PC;

    return 0;
}

void asignar_valor_registro(t_registros *registros, char *nombre_registro, uint32_t valor)
{
    // Registros de 8 bits
    if (strcmp(nombre_registro, "AX") == 0)
        registros->AX = (uint8_t)valor;
    else if (strcmp(nombre_registro, "BX") == 0)
        registros->BX = (uint8_t)valor;
    else if (strcmp(nombre_registro, "CX") == 0)
        registros->CX = (uint8_t)valor;
    else if (strcmp(nombre_registro, "DX") == 0)
        registros->DX = (uint8_t)valor;

    // Registros de 32 bits
    else if (strcmp(nombre_registro, "EAX") == 0)
        registros->EAX = valor;
    else if (strcmp(nombre_registro, "EBX") == 0)
        registros->EBX = valor;
    else if (strcmp(nombre_registro, "ECX") == 0)
        registros->ECX = valor;
    else if (strcmp(nombre_registro, "EDX") == 0)
        registros->EDX = valor;
    else if (strcmp(nombre_registro, "SI") == 0)
        registros->SI = valor;
    else if (strcmp(nombre_registro, "DI") == 0)
        registros->DI = valor;
    else if (strcmp(nombre_registro, "PC") == 0)
        registros->PC = valor;
}

//------------------- Devolución de contexto a KS -------------------//
void devolver_contexto_al_kernel(int socket_kernel, uint32_t pid, t_registros *registros, int8_t motivo, uint32_t direccion_logica, uint32_t tamanio_o_tiempo)
{
    t_paquete *paquete = crear_paquete((op_code)motivo);
    agregar_a_paquete(paquete, &pid, sizeof(uint32_t));
    agregar_a_paquete(paquete, &direccion_logica, sizeof(uint32_t));
    agregar_a_paquete(paquete, &tamanio_o_tiempo, sizeof(uint32_t));
    agregar_a_paquete(paquete, registros, sizeof(t_registros));
    enviar_paquete(paquete, socket_kernel);
    eliminar_paquete(paquete);
}
// ORDEN para KS: Motivo, PID, extra, registros

void devolver_contexto_con_string_al_kernel(int socket_kernel, uint32_t pid, t_registros *registros, int8_t motivo, char *string_extra)
{
    uint32_t tam_string = strlen(string_extra) + 1;
    t_paquete *paquete = crear_paquete((op_code)motivo);
    agregar_a_paquete(paquete, &pid, sizeof(uint32_t));
    agregar_a_paquete(paquete, &tam_string, sizeof(uint32_t));
    agregar_a_paquete(paquete, string_extra, tam_string);
    agregar_a_paquete(paquete, registros, sizeof(t_registros));
    enviar_paquete(paquete, socket_kernel);
    eliminar_paquete(paquete);
}
void devolver_contexto_init_proc_al_kernel(int socket_kernel, uint32_t pid, t_registros *registros, char *archivo, uint32_t prioridad)
{
    uint32_t tam_string = strlen(archivo) + 1;
    t_paquete *paquete = crear_paquete(DESALOJO_INIT_PROC);
    agregar_a_paquete(paquete, &pid, sizeof(uint32_t));
    agregar_a_paquete(paquete, &tam_string, sizeof(uint32_t));
    agregar_a_paquete(paquete, archivo, tam_string);
    agregar_a_paquete(paquete, &prioridad, sizeof(uint32_t));
    agregar_a_paquete(paquete, registros, sizeof(t_registros));
    enviar_paquete(paquete, socket_kernel);
    eliminar_paquete(paquete);
}
void solicitar_contexto_memoria(int socket_memoria, uint32_t pid, t_list *tabla_segmentos, t_log *logger)
{
    // Pedido: op CARGAR_CONTEXTO + PID, va envuelto en paquete
    t_paquete *paquete = crear_paquete(CARGAR_CONTEXTO);
    agregar_a_paquete(paquete, &pid, sizeof(uint32_t));
    enviar_paquete(paquete, socket_memoria);
    eliminar_paquete(paquete);

    // Respuesta: cruda, sin paquete
    int8_t resp;
    if (recv(socket_memoria, &resp, sizeof(int8_t), MSG_WAITALL) <= 0)
    {
        log_error(logger, "## PID: %u - Se perdió la conexión con Kernel Memory al pedir contexto", pid);
        return;
    }

    if (resp != RESP_OK)
    {
        log_error(logger, "## PID: %u - Kernel Memory no pudo enviar el contexto", pid);
        return;
    }

    // Registros (los descartamos: ya los tenemos por DESPACHAR_PROCESO del Kernel Scheduler)
    t_registros registros_km;
    recv(socket_memoria, &registros_km, sizeof(t_registros), MSG_WAITALL);

    // Cantidad de segmentos
    uint32_t cant_segs;
    recv(socket_memoria, &cant_segs, sizeof(uint32_t), MSG_WAITALL);

    for (uint32_t i = 0; i < cant_segs; i++)
    {
        t_segmento *seg = malloc(sizeof(t_segmento));
        recv(socket_memoria, seg, sizeof(t_segmento), MSG_WAITALL);
        list_add(tabla_segmentos, seg);
    }

    log_info(logger, "## PID: %u - Contexto recibido: %u segmentos", pid, cant_segs);
}
