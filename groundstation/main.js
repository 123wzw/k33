const { app, BrowserWindow, ipcMain, dialog } = require('electron');
const path = require('path');
const fs = require('fs');
const os = require('os');

const recordingsDir = path.join(app.getPath('userData'), 'recordings');

if (!fs.existsSync(recordingsDir)) {
  fs.mkdirSync(recordingsDir, { recursive: true });
}

console.log('Recordings directory:', recordingsDir);

function createWindow() {
  const mainWindow = new BrowserWindow({
    width: 1400,
    height: 900,
    minWidth: 1200,
    minHeight: 800,
    webPreferences: {
      nodeIntegration: true,
      contextIsolation: false,
      enableRemoteModule: true,
      webSecurity: false
    },
    icon: path.join(__dirname, 'assets', 'icon.png'),
    title: 'Drone Ground Station'
  });

  mainWindow.loadFile(path.join(__dirname, 'index.html'));

  if (process.argv.includes('--dev')) {
    mainWindow.webContents.openDevTools();
  }

  mainWindow.on('closed', () => {
    mainWindow = null;
  });
}

app.whenReady().then(() => {
  createWindow();

  app.on('activate', () => {
    if (BrowserWindow.getAllWindows().length === 0) {
      createWindow();
    }
  });
});

app.on('window-all-closed', () => {
  if (process.platform !== 'darwin') {
    app.quit();
  }
});

app.on('ready', () => {
  console.log('Drone Ground Station is ready!');
});

ipcMain.handle('get-recordings-dir', async () => {
  return recordingsDir;
});

ipcMain.handle('get-recordings', async () => {
  try {
    const files = fs.readdirSync(recordingsDir);
    const recordings = files
      .filter(f => f.endsWith('.webm'))
      .map(filename => {
        const filePath = path.join(recordingsDir, filename);
        const stats = fs.statSync(filePath);
        const match = filename.match(/recording_(\d{4}-\d{2}-\d{2}_\d{2}-\d{2}-\d{2})\.webm/);
        const timestamp = match ? match[1].replace(/_/g, ' ').replace(/-/g, ':').replace(':', '-', 2) : filename;
        
        return {
          filename,
          path: filePath,
          size: stats.size,
          sizeFormatted: formatFileSize(stats.size),
          createdAt: stats.birthtime,
          timestamp
        };
      })
      .sort((a, b) => b.createdAt - a.createdAt);
    
    return recordings;
  } catch (error) {
    console.error('Error getting recordings:', error);
    return [];
  }
});

ipcMain.handle('save-recording', async (event, arrayBuffer) => {
  try {
    const buffer = Buffer.from(arrayBuffer);
    const now = new Date();
    const timestamp = now.toISOString()
      .replace(/T/, '_')
      .replace(/\..+/, '')
      .replace(/:/g, '-');
    const filename = `recording_${timestamp}.webm`;
    const filePath = path.join(recordingsDir, filename);
    
    fs.writeFileSync(filePath, buffer);
    
    const stats = fs.statSync(filePath);
    
    return {
      success: true,
      filename,
      path: filePath,
      size: stats.size
    };
  } catch (error) {
    console.error('Error saving recording:', error);
    return { success: false, error: error.message };
  }
});

ipcMain.handle('delete-recording', async (event, filename) => {
  try {
    const filePath = path.join(recordingsDir, filename);
    if (fs.existsSync(filePath)) {
      fs.unlinkSync(filePath);
      return { success: true };
    }
    return { success: false, error: 'File not found' };
  } catch (error) {
    console.error('Error deleting recording:', error);
    return { success: false, error: error.message };
  }
});

ipcMain.handle('open-recordings-folder', async () => {
  const { shell } = require('electron');
  shell.openPath(recordingsDir);
  return { success: true };
});

function formatFileSize(bytes) {
  if (bytes === 0) return '0 B';
  const k = 1024;
  const sizes = ['B', 'KB', 'MB', 'GB'];
  const i = Math.floor(Math.log(bytes) / Math.log(k));
  return parseFloat((bytes / Math.pow(k, i)).toFixed(2)) + ' ' + sizes[i];
}
