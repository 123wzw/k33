@echo off
echo ========================================
echo  Starting Signaling Server
echo ========================================

cd server
go mod tidy
go run main.go

pause
