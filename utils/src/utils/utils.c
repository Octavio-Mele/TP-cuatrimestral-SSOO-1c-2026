#include <utils/utils.h>

const char* estado_a_string[] = {
    "NEW", "READY", "EXEC", "BLOCK", "SUSP_READY", "SUSP_BLOCK", "EXIT"
};

t_log* iniciar_logger(char* archivo_log, char* nombre_log)
{
    t_log* nuevo_logger;
    nuevo_logger = log_create(archivo_log, nombre_log, 1, LOG_LEVEL_INFO);
    return nuevo_logger;
}
t_config* iniciar_config(char* nombre_config)
{
	t_config* nuevo_config;
	nuevo_config = config_create(nombre_config);
	return nuevo_config;
}

int iniciar_servidor(t_log* logger, char* puerto) {
    int socket_servidor;

    struct addrinfo hints, *server_info; 

    memset(&hints, 0, sizeof(hints)); //evita valores basura
    hints.ai_family = AF_INET; //indica IPv4 
    hints.ai_socktype = SOCK_STREAM; //indica TCP
    hints.ai_flags = AI_PASSIVE; //indica q el socket se va a usar para aceptar conexiones entrantes

    
    getaddrinfo(NULL, puerto, &hints, &server_info);//obtiene información de red necesaria para crear y bindear el socket

    
    socket_servidor = socket(server_info->ai_family, server_info->ai_socktype, server_info->ai_protocol); //crea el socket servidor
    
    
    int yes = 1;
    setsockopt(socket_servidor, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(int));

    
    if (bind(socket_servidor, server_info->ai_addr, server_info->ai_addrlen) != 0) {
        log_error(logger, "Falló el bind en el puerto %s", puerto);
        freeaddrinfo(server_info);
        return -1;
    }

    listen(socket_servidor, SOMAXCONN); //socket en modo escucha

    freeaddrinfo(server_info);
    log_info(logger, "Servidor listo para recibir conexiones en el puerto %s", puerto);

    return socket_servidor;
}

int esperar_cliente(t_log* logger, int socket_servidor) {
    int socket_cliente = accept(socket_servidor, NULL, NULL); //accept queda bloqueado hasta q llegue una nueva conexion

    if (socket_cliente == -1) {
        log_error(logger, "Error al aceptar un cliente");
        return -1;
    }

    log_info(logger, "Se conecto un cliente! (Socket FD: %d)", socket_cliente);

    return socket_cliente;
}
int crear_conexion(char *ip, char* puerto)
{
	struct addrinfo hints;
	struct addrinfo *server_info;
 //configura el tipo de conexión que se quiere crear:
	memset(&hints, 0, sizeof(hints));
	hints.ai_family = AF_INET;
	hints.ai_socktype = SOCK_STREAM;
	hints.ai_flags = AI_PASSIVE;

	getaddrinfo(ip, puerto, &hints, &server_info);

    int socket_cliente = socket(server_info->ai_family,
                         server_info->ai_socktype,
                         server_info->ai_protocol); //crea el socket cliente

	connect(socket_cliente, server_info->ai_addr, server_info->ai_addrlen); 

	freeaddrinfo(server_info);

	return socket_cliente;
}

void* atender_cliente(void* arg)
{
    t_args_cliente* datos = (t_args_cliente*) arg; //casteo a lo q necesito para el hilo

    int cliente_fd = datos->cliente_fd;
    t_log *logger = datos->logger;

    free(datos);

    int8_t respuesta_ok = 0;
    int8_t tipo_modulo; 

    int bytes = recv(cliente_fd, &tipo_modulo, sizeof(int8_t), MSG_WAITALL); //devuelve el tipo de modulo q se conecto

    if(bytes <= 0) //la conexion falló
    {
        close(cliente_fd);
        return NULL;
    }

    switch(tipo_modulo) 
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
            atender_io(cliente_fd, logger);
            send(cliente_fd, &respuesta_ok, sizeof(int8_t), 0);
            break;

        default:
            log_warning(logger, "Módulo desconocido en socket %d", cliente_fd);
            close(cliente_fd);
            break;
    }

    return NULL;
}
void atender_io(int cliente_fd, t_log* logger)
{
    int8_t tipo_io;

    recv(cliente_fd, &tipo_io, sizeof(int8_t), MSG_WAITALL);

    switch(tipo_io)
    {
        case TIPO_IO_STDIN:
            log_info(logger, "## IO STDIN conectada");
            break;

        case TIPO_IO_STDOUT:
            log_info(logger, "## IO STDOUT conectada");
            break;

        case TIPO_IO_SLEEP:
            log_info(logger, "## IO SLEEP conectada");
            break;

        default:
            log_warning(logger, "Tipo de IO desconocido: %d", tipo_io);
            break;
    }
}

void atender_kernel_scheduler(int cliente_fd, t_log* logger)
{
    log_info(logger, "## Kernel Scheduler conectado");
} 

void atender_cpu(int cliente_fd, t_log* logger)
{
    int32_t id_cpu_int;
    int bytes = recv(cliente_fd, &id_cpu_int, sizeof(int32_t), MSG_WAITALL);//recibe el id del CPU
    log_info(logger, "## CPU %d Conectada", id_cpu_int);
}
 

void atender_memory_stick(int cliente_fd, t_log* logger)
{
    log_info(logger, "## Memory stick conectado");// hay que agregar el tamaño para los logs minimos
} 
