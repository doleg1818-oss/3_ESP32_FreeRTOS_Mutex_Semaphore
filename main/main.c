#include <stdio.h>
#include <stdbool.h>
#include <unistd.h>

#include "esp_mesh.h"
#include "freertos/FreeRTOS.h"
#include "freertos/projdefs.h"
#include "freertos/task.h"
#include "freertos/queue.h"

#include "esp_log.h"
#include "portmacro.h"
#include "inttypes.h" 

#include "esp_system.h"
#include "string.h"
#include "sdkconfig.h"
#include "esp_cpu.h"

#include "freertos/semphr.h"
#include "driver/gpio.h"

	
#define PRODUCER_TASK_SIZE					2048 	
#define PRODUCER_TASK_PRIORITY				5

#define CASTOMER_TASK_SIZE					2048 	
#define CASTOMER_TASK_PRIORITY				5

#define CONTROLLER_TASK_SIZE				3072
#define CONTROLLER_TASK_PRIORITY			8 

#define TEST_CORE							1

#define BUTTON_GPIO							GPIO_NUM_4
				
// Actions bites
#define PRODUSER_FINISHED_BIT				(1UL << 0)
#define CASTOMER_FINISHED_BIT				(1UL << 1)
#define ALL_FINISHED_BITS (PRODUSER_FINISHED_BIT | CASTOMER_FINISHED_BIT)

static const char *TAG = "BYNARY ISR";

#define BUTTON_TASK_SIZE			2048
#define BUTTON_TASK_PRIORITY		5 
#define BUTTON_TASK_CORE			1

static const uint32_t button_debpunce_time_ms = 200U;

static SemaphoreHandle_t button_seamphore = NULL;
static TaskHandle_t button_worker_task_handle = NULL;

static void button_isr_handler(void *argument)
{
	(void)argument;
	
	BaseType_t higher_priority_task_woken = pdFALSE;
	
	xSemaphoreGiveFromISR(button_seamphore, &higher_priority_task_woken); // Не розумію що робить цей код і чому?
	
	if(higher_priority_task_woken == pdTRUE)   
	{
		portYIELD_FROM_ISR();
	}
}

static esp_err_t button_gpio_init(void)
{
	gpio_config_t button_config = 
	{
		.pin_bit_mask = (1ULL << BUTTON_GPIO),
		.mode = GPIO_MODE_INPUT,
		.pull_up_en = GPIO_PULLUP_ENABLE,
		.pull_down_en = GPIO_PULLDOWN_DISABLE,
		.intr_type = GPIO_INTR_NEGEDGE
	};
	
	esp_err_t status = gpio_config(&button_config);
	if(status != ESP_OK)
	{
		ESP_LOGE(TAG, "Failed to config GPIO. Status %s", esp_err_to_name(status));
		return status;
	} 
	// Setup comon GPIO ISR servise.        										
	status = gpio_install_isr_service(0);
	
	if(status != ESP_OK)
	{
		ESP_LOGE(TAG, "Failed to config GPIO SERVISE. Status %s", esp_err_to_name(status));
		return status;
	}
	
	// Add handler for BUTTON_GPIO
	status = gpio_isr_handler_add(BUTTON_GPIO, button_isr_handler, NULL);
	if(status != ESP_OK)
	{
		ESP_LOGE(TAG, "Failed to config GPIO handler. Status %s", esp_err_to_name(status));
		gpio_uninstall_isr_service();
		return status;
	}
	ESP_LOGI(TAG, "Button configuration on GPIO%d", BUTTON_GPIO);
	return ESP_OK;
}

static void button_worker_task(void * parameters)
{
	(void)parameters;
	static const char *TAG = "BUTTON WORKER TASK";
	 
	uint32_t button_press_count = 0;
	
	const TickType_t debounce_ticks = pdMS_TO_TICKS(button_debpunce_time_ms);
	
	TickType_t last_eccepted_tick = xTaskGetTickCount() - debounce_ticks;
	
	ESP_LOGI(TAG, "Created and waiting for button interrupt");
	
	for(;;)
	{
		BaseType_t status = xSemaphoreTake(button_seamphore, portMAX_DELAY);	// Любий дребізг
		if(status == pdTRUE)
		{
			TickType_t current_tick = xTaskGetTickCount();
			TickType_t elapsed_ticks = current_tick - last_eccepted_tick;
			
			// Software button debounce
			if((elapsed_ticks >= debounce_ticks) && (gpio_get_level(BUTTON_GPIO) == 0))
			{
				  last_eccepted_tick = current_tick;
				  button_press_count++;
				  ESP_LOGI(TAG, "Button press accepted, counr=%" PRIu32, button_press_count );
				 
				  // PROCESS BUTTON JH SOME ACTION	  
			}
			else 
			{
				ESP_LOGI(TAG, "Button bounce ignored");
			}
		}
	}
}

void app_main(void)
{
	ESP_LOGI(TAG, "Aplication started");
	
	button_seamphore = xSemaphoreCreateBinary();
	if(button_seamphore == NULL)
	{
		ESP_LOGE(TAG, "Failed create button_seamphore");
		return;
	}
	
	BaseType_t status = xTaskCreatePinnedToCore(button_worker_task, "button_worker_task", PRODUCER_TASK_SIZE, NULL, PRODUCER_TASK_PRIORITY, &button_worker_task_handle, TEST_CORE);
	if(status != pdPASS)
	{
		ESP_LOGE(TAG, "Failer create button_worker_task");
		
		vSemaphoreDelete(button_seamphore);
		button_seamphore = NULL;
		return;
	}
	
	esp_err_t gpio_status = button_gpio_init();
	if(gpio_status != ESP_OK)
	{
		ESP_LOGE(TAG, "Failed to init  button_gpio_init");
		
		vSemaphoreDelete(button_seamphore);
		button_seamphore = NULL;
		
		vTaskDelete(button_worker_task_handle);
		button_worker_task_handle = NULL;
		
		return;
	}
	
	ESP_LOGI(TAG, "Tasks  button_worker_task created");	
}






















