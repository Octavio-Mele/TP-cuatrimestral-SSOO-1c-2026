#include <utils/utils.h>

void saludar(char* quien) {
    printf("Hola desde %s!!\n", quien);
}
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

    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;       
    hints.ai_socktype = SOCK_STREAM; 
    hints.ai_flags = AI_PASSIVE;     

    
    getaddrinfo(NULL, puerto, &hints, &server_info);

    
    socket_servidor = socket(server_info->ai_family, server_info->ai_socktype, server_info->ai_protocol);
    
    
    int yes = 1;
    setsockopt(socket_servidor, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(int));

    
    if (bind(socket_servidor, server_info->ai_addr, server_info->ai_addrlen) != 0) {
        log_error(logger, "Falló el bind en el puerto %s", puerto);
        freeaddrinfo(server_info);
        return -1;
    }

    listen(socket_servidor, SOMAXCONN);

    freeaddrinfo(server_info);
    log_info(logger, "Servidor listo para recibir conexiones en el puerto %s", puerto);

    return socket_servidor;
}

int esperar_cliente(t_log* logger, int socket_servidor) {
    int socket_cliente = accept(socket_servidor, NULL, NULL);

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

	memset(&hints, 0, sizeof(hints));
	hints.ai_family = AF_INET;
	hints.ai_socktype = SOCK_STREAM;
	hints.ai_flags = AI_PASSIVE;

	getaddrinfo(ip, puerto, &hints, &server_info);

    int socket_cliente = socket(server_info->ai_family,
                         server_info->ai_socktype,
                         server_info->ai_protocol);

	connect(socket_cliente, server_info->ai_addr, server_info->ai_addrlen);

	freeaddrinfo(server_info);

	return socket_cliente;
}