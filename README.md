#  Nodo de Control y Potencia - ESP8266 (NodeMCU) 

Este repositorio contiene el firmware para el **Nodo de Actuación** del sistema de riego inteligente. Este dispositivo se encarga de la monitorización de variables físicas y la ejecución de la etapa de potencia para el bombeo de agua.

---

##  Especificaciones Técnicas
* **Microcontrolador**: ESP8266 (NodeMCU v3).
* **Control de Potencia**: Módulo de relé optoacoplado para aislamiento galvánico.
* **Sensorización**: Lectura analógica de humedad del suelo con calibración dinámica.
* **Servidor Web Local**: Interfaz HTTP embebida para control manual y visualización de estado sin necesidad de internet.

---

##  Características del Software
* **Arquitectura No Bloqueante**: Uso de `millis()` para garantizar que el servidor web responda instantáneamente mientras se monitoriza el sensor.
* **Gestión de Histéresis**: Algoritmo implementado para evitar el "chattering" (conmutación rápida) del relé ante variaciones mínimas de humedad.
* **Seguridad Electromagnética**: Código optimizado para manejar reinicios por ruido EMI generado por el motor de la bomba.

---

##  Esquema de Conexiones Rápido
| Componente | Pin ESP8266 | Función |
| :--- | :--- | :--- |
| **Sensor Humedad** | `A0` | Entrada Analógica |
| **Módulo Relé** | `D1` | Control de Bomba |
| **Alimentación** | `Vin / 5V` | Entrada desde MB102 |

---

##  Notas sobre Alimentación
Este nodo admite una configuración de alimentación versátil diseñada para el mantenimiento:
1. **Modo Estable (Recomendado)**: Fuente de alimentación conmutada de **12V 2A** a través del módulo MB102 para evitar caídas de tensión durante el arranque del motor.
2. **Modo Portátil**: Pila de **9V** para comprobaciones rápidas de funcionamiento en campo.

---

##  Autor
* **Alumno**: Juan Manuel Pascual Martínez 
* **Proyecto**: TFG Mantenimiento Electrónico - Almería 2026 en IES EL ARGAR
