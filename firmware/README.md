query the alpaca server

echo discover | ncat -u -w 1 192.168.1.255 32227

Invoke-RestMethod -Uri "http://<ESP_IP>/api/v1/devices"


If DEBUG is defined (in config.h)

POST (works with current endpoints):
Invoke-RestMethod -Uri "http://<ESP_IP>/api/v1/dewstrip/1/on" -Method Post
Invoke-RestMethod -Uri "http://<ESP_IP>/api/v1/dewstrip/2/off" -Method Post

PUT (also supported now):
Invoke-RestMethod -Uri "http://<ESP_IP>/api/v1/dewstrip/1/on" -Method Put
Invoke-RestMethod -Uri "http://<ESP_IP>/api/v1/dewstrip/3/off" -Method Put

Quick curl alternative (Windows):
curl -X POST http://<IP>/api/v1/dewstrip/1/on
curl -X PUT  http://<IP>/api/v1/dewstrip/2/off


Answer (serial log):
    Dew states: 1= 2=0 3=0

Each successful POST/PUT returns JSON: {"result":"ok"} (or {"result":"error"} on parse failure).





