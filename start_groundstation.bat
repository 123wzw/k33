@echo off
echo ========================================
echo  Starting Ground Station
echo ========================================

cd groundstation
if not exist "node_modules" (
    echo Installing dependencies...
    npm install
)

npm start

pause
