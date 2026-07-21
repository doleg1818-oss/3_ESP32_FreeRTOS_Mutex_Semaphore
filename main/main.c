#include <stdio.h>
#include <stdbool.h>
#include <unistd.h>

#include "esp_mesh.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"

#include "esp_log.h"
#include "portmacro.h"
#include "inttypes.h" 

#include "esp_system.h"
#include "string.h"
#include "sdkconfig.h"
#include "esp_cpu.h"

 
static const char *TAG = "MUTEX AND SEMAPHORE";



void app_main(void)
{
	ESP_LOGI(TAG, "Aplication started");
	

		/*BaseType_t status = xTaskCreatePinnedToCore(priority_controller_task, "priority_controller_task",STATE_CONTROLLER_TASKK_SIZE, NULL, STATE_CONTROLLER_PRIORITY, &priority_controller_handle, CHEDULER_TEST_CORE);
		if(status != pdPASS)
		{
			ESP_LOGI(TAG, "Failed to cteate priority_controller_task");
		}*/


	ESP_LOGI(TAG, "Tasks and queue create susesfuly");	
}



























