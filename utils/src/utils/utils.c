#include <utils/utils.h>

const char *estado_a_string[] = {
    "NEW", "READY", "EXEC", "BLOCK", "SUSP_READY", "SUSP_BLOCK", "EXIT"};

t_log *iniciar_logger(char *archivo_log, char *nombre_log)
{
    t_log *nuevo_logger;
    nuevo_logger = log_create(archivo_log, nombre_log, 1, LOG_LEVEL_INFO);
    return nuevo_logger;
}
t_config *iniciar_config(char *nombre_config)
{
    t_config *nuevo_config;
    nuevo_config = config_create(nombre_config);
    return nuevo_config;
}

int iniciar_servidor(t_log *logger, char *puerto)
{
    int socket_servidor;

    struct addrinfo hints, *server_info;

    memset(&hints, 0, sizeof(hints)); // evita valores basura
    hints.ai_family = AF_INET;        // indica IPv4
    hints.ai_socktype = SOCK_STREAM;  // indica TCP
    hints.ai_flags = AI_PASSIVE;      // indica q el socket se va a usar para aceptar conexiones entrantes

    getaddrinfo(NULL, puerto, &hints, &server_info); // obtiene información de red necesaria para crear y bindear el socket

    socket_servidor = socket(server_info->ai_family, server_info->ai_socktype, server_info->ai_protocol); // crea el socket servidor

    int yes = 1;
    setsockopt(socket_servidor, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(int));

    if (bind(socket_servidor, server_info->ai_addr, server_info->ai_addrlen) != 0)
    {
        log_error(logger, "Falló el bind en el puerto %s", puerto);
        freeaddrinfo(server_info);
        return -1;
    }

    listen(socket_servidor, SOMAXCONN); // socket en modo escucha

    freeaddrinfo(server_info);
    log_info(logger, "Servidor listo para recibir conexiones en el puerto %s", puerto);

    return socket_servidor;
}

int esperar_cliente(t_log *logger, int socket_servidor)
{
    int socket_cliente = accept(socket_servidor, NULL, NULL); // accept queda bloqueado hasta q llegue una nueva conexion

    if (socket_cliente == -1)
    {
        log_error(logger, "Error al aceptar un cliente");
        return -1;
    }

    log_info(logger, "Se conecto un cliente! (Socket FD: %d)", socket_cliente);

    return socket_cliente;
}
int crear_conexion(char *ip, char *puerto)
{
    struct addrinfo hints;
    struct addrinfo *server_info = NULL;

    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    int resultado = getaddrinfo(
        ip,
        puerto,
        &hints,
        &server_info
    );

    if (resultado != 0)
    {
        return -1;
    }

    int socket_cliente = socket(
        server_info->ai_family,
        server_info->ai_socktype,
        server_info->ai_protocol
    );

    if (socket_cliente == -1)
    {
        freeaddrinfo(server_info);
        return -1;
    }

    if (connect(
            socket_cliente,
            server_info->ai_addr,
            server_info->ai_addrlen
        ) == -1)
    {
        close(socket_cliente);
        freeaddrinfo(server_info);
        return -1;
    }

    freeaddrinfo(server_info);
    return socket_cliente;
}
void *serializar_paquete(t_paquete *paquete, int bytes) // agrega los datos al buffer
{
    void *magic = malloc(bytes);
    int desplazamiento = 0;

    memcpy(magic + desplazamiento, &(paquete->codigo_operacion), sizeof(int));
    desplazamiento += sizeof(int);
    memcpy(magic + desplazamiento, &(paquete->buffer->size), sizeof(int));
    desplazamiento += sizeof(int);
    memcpy(magic + desplazamiento, paquete->buffer->stream, paquete->buffer->size);
    desplazamiento += paquete->buffer->size;

    return magic;
}
void crear_buffer(t_paquete *paquete)
{
    paquete->buffer = malloc(sizeof(t_buffer));
    paquete->buffer->size = 0;
    paquete->buffer->stream = NULL;
}
t_paquete *crear_paquete(op_code codigo)
{
    t_paquete *paquete = malloc(sizeof(t_paquete));
    paquete->codigo_operacion = codigo; // <--- Ahora es dinámico
    crear_buffer(paquete);
    return paquete;
}
t_list *recibir_paquete(int socket_cliente)
{
    int size = 0;
    int desplazamiento = 0;
    void *buffer = NULL;

    // 1. Recibimos el tamaño total del stream de datos
    ssize_t bytes_leidos = recv(socket_cliente, &size, sizeof(int), MSG_WAITALL);
    if (bytes_leidos <= 0)
        return NULL;

    if (size > 0)
    {
        // 2. Recibimos todo el contenido de una sola vez
        buffer = malloc(size);
        recv(socket_cliente, buffer, size, MSG_WAITALL);
    }

    t_list *valores = list_create();

    // 3. Vamos "descosiendo" el buffer
    while (desplazamiento < size)
    {
        int tamanio;
        // Leemos cuánto mide el próximo dato
        memcpy(&tamanio, buffer + desplazamiento, sizeof(int));
        desplazamiento += sizeof(int);

        // Reservamos memoria para el dato y lo copiamos
        void *valor = malloc(tamanio);
        memcpy(valor, buffer + desplazamiento, tamanio);
        desplazamiento += tamanio;

        // Lo agregamos a nuestra lista
        list_add(valores, valor);
    }

    free(buffer);
    return valores;
}

void enviar_creacion_proceso_a_memoria(int socket_memoria, uint32_t pid, char *path)
{
    t_paquete *paquete = crear_paquete(CREAR_PROCESO);

    agregar_a_paquete(paquete, &pid, sizeof(uint32_t));
    agregar_a_paquete(paquete, path, strlen(path) + 1);

    enviar_paquete(paquete, socket_memoria);
    eliminar_paquete(paquete);
}

int recibir_operacion(int socket_cliente)
{
    int cod_op;
    if (recv(socket_cliente, &cod_op, sizeof(int), MSG_WAITALL) > 0)
        return cod_op;
    else
    {
        close(socket_cliente);
        return -1; // Conexión cerrada
    }
}
void agregar_a_paquete(t_paquete *paquete, void *valor, int tamanio)
{
    paquete->buffer->stream = realloc(paquete->buffer->stream, paquete->buffer->size + tamanio + sizeof(int));

    memcpy(paquete->buffer->stream + paquete->buffer->size, &tamanio, sizeof(int));
    memcpy(paquete->buffer->stream + paquete->buffer->size + sizeof(int), valor, tamanio);

    paquete->buffer->size += tamanio + sizeof(int);
}
void enviar_paquete(t_paquete *paquete, int socket_cliente)
{
    int bytes = paquete->buffer->size + 2 * sizeof(int);
    void *a_enviar = serializar_paquete(paquete, bytes);

    send(socket_cliente, a_enviar, bytes, MSG_NOSIGNAL);

    free(a_enviar);
}
void eliminar_paquete(t_paquete *paquete)
{
    free(paquete->buffer->stream);
    free(paquete->buffer);
    free(paquete);
}

void *atender_cliente(void *arg)
{
    t_args_cliente *datos = (t_args_cliente *)arg; // casteo a lo q necesito para el hilo

    int cliente_fd = datos->cliente_fd;
    t_log *logger = datos->logger;

    free(datos);

    int8_t respuesta_ok = 0;
    int8_t tipo_modulo;

    int bytes = recv(cliente_fd, &tipo_modulo, sizeof(int8_t), MSG_WAITALL); // devuelve el tipo de modulo q se conecto

    if (bytes <= 0) // la conexion falló
    {
        close(cliente_fd);
        return NULL;
    }

    switch (tipo_modulo)
    {
    case CPU:
        atender_cpu(cliente_fd, logger);
        send(cliente_fd, &respuesta_ok, sizeof(int8_t), 0);
        break;

    case MEMORY_STICK:
        atender_memory_stick(cliente_fd, logger);
        send(cliente_fd, &respuesta_ok, sizeof(int8_t), 0);
        break;

    case KERNEL_SCHEDULER:
        atender_kernel_scheduler(cliente_fd, logger);
        send(cliente_fd, &respuesta_ok, sizeof(int8_t), 0);
        break;
    case SWAP:
        log_info(logger, "## Swap conectado");
        send(cliente_fd, &respuesta_ok, sizeof(int8_t), 0);
        break;

    case IO:
        int8_t tipo_io;
        recv(cliente_fd, &tipo_io, sizeof(int8_t), MSG_WAITALL);

        log_info(logger, "## IO tipo %d conectado", tipo_io);

        send(cliente_fd, &respuesta_ok, sizeof(int8_t), 0);
        break;
    default:
        log_warning(logger, "Módulo desconocido en socket %d", cliente_fd);
        close(cliente_fd);
        break;
    }

    return NULL;
}

char *tipo_io_to_string(t_tipo_io tipo_io)
{
    switch (tipo_io)
    {
    case TIPO_IO_STDIN:
        return "STDIN";

    case TIPO_IO_STDOUT:
        return "STDOUT";

    case TIPO_IO_SLEEP:
        return "SLEEP";

    default:
        return "DESCONOCIDO";
    }
}
void enviar_solicitud_io(int socket_io, t_tipo_io tipo_io, uint32_t pid, uint32_t parametro, void *contenido, uint32_t tam_contenido, t_log *logger)
{
    t_paquete *paquete = crear_paquete(tipo_io);

    agregar_a_paquete(paquete, &pid, sizeof(uint32_t));
    agregar_a_paquete(paquete, &parametro, sizeof(uint32_t));

    if (tam_contenido > 0)
    {
        agregar_a_paquete(paquete, contenido, tam_contenido);
    }

    enviar_paquete(paquete, socket_io);
    eliminar_paquete(paquete);

    log_info(logger, "## Solicitud enviada a IO %s - PID: %u", tipo_io_to_string(tipo_io), pid);
}
void *recibir_respuesta_io(int socket_io)
{
    int cod_op = recibir_operacion(socket_io);
    if (cod_op == -1)
        return NULL;

    t_list *valores = recibir_paquete(socket_io);
    void *contenido = NULL;

    if (list_size(valores) > 0)
    {
        contenido = list_get(valores, 0);
        list_remove(valores, 0); // lo sacamos para que no se libere abajo
    }

    list_destroy_and_destroy_elements(valores, free);
    return contenido; // NULL para STDOUT/SLEEP (no traen contenido de vuelta)
}

bool atender_solicitud_io(int socket_scheduler, t_log* logger) 
{
    int cod_op = recibir_operacion(socket_scheduler);
    if (cod_op == -1) return false; 

    t_list* parametros = recibir_paquete(socket_scheduler);
    if (parametros == NULL) return false; 

    uint32_t *pid_recv = list_get(parametros, 0);
    uint32_t *param_recv = list_get(parametros, 1);
    uint32_t pid = *pid_recv;
    uint32_t parametro = *param_recv;

    switch (cod_op)
    {
    case TIPO_IO_STDIN:
    {
        log_info(logger, "## PID: %u - Inicio de IO", pid);
        log_info(logger, "## PID: %u - Ingrese %u caracteres:", pid, parametro);

        char *entrada = malloc(parametro);
        char linea[1024];
        fgets(linea, sizeof(linea), stdin);
        linea[strcspn(linea, "\n")] = '\0';

        uint32_t leidos = strlen(linea);
        for (uint32_t i = 0; i < parametro; i++)
            entrada[i] = (i < leidos) ? linea[i] : '\0';

        enviar_respuesta_io(socket_scheduler, TIPO_IO_STDIN, entrada, parametro);
        log_info(logger, "## PID: %u - Fin de IO", pid);
        free(entrada);
        break;
    }

    case TIPO_IO_STDOUT:
    {
        void *contenido = list_get(parametros, 2);

        log_info(logger, "## PID: %u - Inicio de IO", pid);
        log_info(logger, "## PID: %u - %.*s", pid, parametro, (char *)contenido);

        enviar_respuesta_io(socket_scheduler, TIPO_IO_STDOUT, NULL, 0);
        log_info(logger, "## PID: %u - Fin de IO", pid);
        break;
    }

    case TIPO_IO_SLEEP:
    {
        log_info(logger, "## PID: %u - Inicio de IO", pid);
        log_info(logger, "## PID: %u - Haciendo sleep por %u milisegundos.", pid, parametro);

        usleep(parametro * 1000);

        enviar_respuesta_io(socket_scheduler, TIPO_IO_SLEEP, NULL, 0);
        log_info(logger, "## PID: %u - Fin de IO", pid);
        break;
    }

    default:
        log_warning(logger, "Operacion IO desconocida: %d", cod_op);
        break;
    }

    list_destroy_and_destroy_elements(parametros, free);
    return true;
}

void enviar_respuesta_io(int socket_scheduler, t_tipo_io tipo_io, void *contenido, uint32_t tam_contenido)
{
    t_paquete *paquete = crear_paquete(tipo_io);

    if (tam_contenido > 0)
    {
        agregar_a_paquete(paquete, contenido, tam_contenido);
    }

    enviar_paquete(paquete, socket_scheduler);
    eliminar_paquete(paquete);
}

void atender_kernel_scheduler(int cliente_fd, t_log *logger)
{
    log_info(logger, "## Kernel Scheduler conectado");
}

void atender_cpu(int cliente_fd, t_log *logger)
{
    int32_t id_cpu_int;
    int bytes = recv(cliente_fd, &id_cpu_int, sizeof(int32_t), MSG_WAITALL); // recibe el id del CPU
    log_info(logger, "## CPU %d Conectada", id_cpu_int);
}

void atender_memory_stick(int cliente_fd, t_log *logger)
{
    log_info(logger, "## Memory stick conectado"); // hay que agregar el tamaño para los logs minimos
}
