REVENG TAB: CARD HTML PARA DASHBOARD CLEANUP
═════════════════════════════════════════════════════════════════════════════

Este documento proporciona el código HTML, CSS y JavaScript para agregar un card
en el tab REVENG que controle el simulador de "Dashboard Cleanup".

═════════════════════════════════════════════════════════════════════════════
A. ESTRUCTURA HTML DEL CARD
═════════════════════════════════════════════════════════════════════════════

Ubicación en index.html:
  En la sección tab#reveng, dentro del contenedor de cards, añade:

```html
<!-- ═════════════════════════════════════════════════════════════════════ -->
<!-- DASHBOARD CLEANUP - SIMULAR VEHÍCULO SANO                             -->
<!-- ═════════════════════════════════════════════════════════════════════ -->

<div class="card dashboard-cleanup-card">
    <div class="card-header">
        <h3>🚗 Dashboard Cleanup</h3>
        <span class="status-badge" id="dashboard-status">Detenido</span>
    </div>
    
    <div class="card-body">
        <!-- Descripción -->
        <div class="info-section">
            <p class="description">
                <strong>Función:</strong> Simula un vehículo en perfecto estado,
                limpiando testigos y habilitando condiciones de arranque.
            </p>
            <p class="note">
                ℹ️ El ECM/BCM requieren diálogo constante. Sin estos mensajes,
                los testigos se activan en ~2-5 segundos.
            </p>
        </div>
        
        <!-- Controles principales -->
        <div class="control-section">
            <button id="btn-dashboard-start" class="btn btn-success btn-lg">
                🚀 Iniciar Cleanup
            </button>
            <button id="btn-dashboard-stop" class="btn btn-danger btn-lg" disabled>
                🛑 Detener Cleanup
            </button>
        </div>
        
        <!-- Información de mensajes -->
        <div class="messages-section">
            <h4>Mensajes Enviados (5 IDs):</h4>
            <table class="messages-table">
                <thead>
                    <tr>
                        <th>ID CAN</th>
                        <th>Descripción</th>
                        <th>Frecuencia</th>
                        <th>Payload</th>
                    </tr>
                </thead>
                <tbody>
                    <tr>
                        <td><code>0x1F5</code></td>
                        <td>TCM (Gear = Park)</td>
                        <td>20ms</td>
                        <td><code>02 00 00 00...</code></td>
                    </tr>
                    <tr>
                        <td><code>0x1A1</code></td>
                        <td>ABS (Frenos OK)</td>
                        <td>50ms</td>
                        <td><code>00 00 00 00 01...</code></td>
                    </tr>
                    <tr>
                        <td><code>0x430</code></td>
                        <td>Airbag SDM (OK)</td>
                        <td>100ms</td>
                        <td><code>00 00 00 00...</code></td>
                    </tr>
                    <tr>
                        <td><code>0x19D</code></td>
                        <td>Engine Status</td>
                        <td>25ms</td>
                        <td><code>00 00 00 1F...</code></td>
                    </tr>
                    <tr>
                        <td><code>0x34A</code></td>
                        <td>TPMS (30 PSI)</td>
                        <td>100ms</td>
                        <td><code>1E 1E 1E 1E...</code></td>
                    </tr>
                </tbody>
            </table>
        </div>
        
        <!-- Estadísticas -->
        <div class="stats-section">
            <div class="stat-box">
                <label>Frames Enviados:</label>
                <span id="dashboard-frames">0</span>
            </div>
            <div class="stat-box">
                <label>Tiempo Activo:</label>
                <span id="dashboard-time">0:00</span>
            </div>
            <div class="stat-box">
                <label>Estado:</label>
                <span id="dashboard-state" class="state-label">Inactivo</span>
            </div>
        </div>
        
        <!-- Opciones avanzadas -->
        <div class="advanced-section">
            <button id="btn-dashboard-info" class="btn btn-info btn-sm">
                ℹ️ Detalles de Mensajes
            </button>
            <button id="btn-dashboard-monitor" class="btn btn-info btn-sm">
                📊 Ver en Monitor
            </button>
        </div>
    </div>
    
    <div class="card-footer">
        <small>
            ✅ Compatible con: TCM Simulator, PRNDL Simulator, Monitor
            <br/>
            ⚠️ Requiere: CAN-HS conectado @ 500kbps
        </small>
    </div>
</div>

<!-- Fin del Dashboard Cleanup Card -->
```

═════════════════════════════════════════════════════════════════════════════
B. ESTILOS CSS
═════════════════════════════════════════════════════════════════════════════

Agregar al archivo styles.css:

```css
/* ════════════════════════════════════════════════════════════════════════ */
/* Dashboard Cleanup Card Styles */
/* ════════════════════════════════════════════════════════════════════════ */

.dashboard-cleanup-card {
    border: 2px solid #4CAF50;
    box-shadow: 0 4px 8px rgba(76, 175, 80, 0.15);
    background: linear-gradient(135deg, #f5fff5 0%, #ffffff 100%);
}

.dashboard-cleanup-card .card-header {
    background: linear-gradient(135deg, #4CAF50 0%, #45a049 100%);
    color: white;
    display: flex;
    justify-content: space-between;
    align-items: center;
    padding: 1rem;
    border-radius: 4px 4px 0 0;
}

.dashboard-cleanup-card .card-header h3 {
    margin: 0;
    font-size: 1.3rem;
}

.status-badge {
    padding: 0.4rem 0.8rem;
    border-radius: 20px;
    font-size: 0.85rem;
    font-weight: bold;
    background: rgba(255, 255, 255, 0.3);
    color: white;
}

.status-badge.active {
    background: #FFD700;
    color: #333;
    animation: pulse 1.5s infinite;
}

@keyframes pulse {
    0%, 100% {
        opacity: 1;
    }
    50% {
        opacity: 0.7;
    }
}

.dashboard-cleanup-card .info-section {
    padding: 1rem;
    background: #f9f9f9;
    border-radius: 4px;
    margin-bottom: 1rem;
}

.dashboard-cleanup-card .description {
    margin: 0.5rem 0;
    color: #333;
    line-height: 1.5;
}

.dashboard-cleanup-card .note {
    margin: 0.5rem 0;
    padding: 0.5rem;
    background: #e3f2fd;
    border-left: 3px solid #2196F3;
    color: #1565c0;
    font-size: 0.9rem;
}

.control-section {
    display: grid;
    grid-template-columns: 1fr 1fr;
    gap: 0.5rem;
    margin-bottom: 1rem;
}

.btn-lg {
    padding: 0.75rem 1.5rem;
    font-size: 1rem;
    font-weight: bold;
    border: none;
    border-radius: 4px;
    cursor: pointer;
    transition: all 0.3s;
}

.btn-success {
    background: #4CAF50;
    color: white;
}

.btn-success:hover:not(:disabled) {
    background: #45a049;
    transform: translateY(-2px);
    box-shadow: 0 4px 8px rgba(76, 175, 80, 0.3);
}

.btn-danger {
    background: #f44336;
    color: white;
}

.btn-danger:hover:not(:disabled) {
    background: #da190b;
    transform: translateY(-2px);
    box-shadow: 0 4px 8px rgba(244, 67, 54, 0.3);
}

.btn:disabled {
    opacity: 0.5;
    cursor: not-allowed;
}

.messages-section {
    margin-bottom: 1rem;
}

.messages-section h4 {
    margin-top: 0;
    color: #333;
    border-bottom: 2px solid #4CAF50;
    padding-bottom: 0.5rem;
}

.messages-table {
    width: 100%;
    border-collapse: collapse;
    font-size: 0.9rem;
}

.messages-table thead {
    background: #f0f0f0;
}

.messages-table th {
    padding: 0.5rem;
    text-align: left;
    font-weight: bold;
    color: #333;
    border-bottom: 1px solid #ddd;
}

.messages-table td {
    padding: 0.5rem;
    border-bottom: 1px solid #eee;
}

.messages-table code {
    background: #f5f5f5;
    padding: 0.2rem 0.4rem;
    border-radius: 3px;
    font-family: 'Courier New', monospace;
    font-size: 0.85rem;
}

.stats-section {
    display: grid;
    grid-template-columns: repeat(3, 1fr);
    gap: 1rem;
    margin-bottom: 1rem;
}

.stat-box {
    background: #f9f9f9;
    padding: 1rem;
    border-radius: 4px;
    text-align: center;
    border: 1px solid #ddd;
}

.stat-box label {
    display: block;
    font-size: 0.85rem;
    color: #666;
    margin-bottom: 0.3rem;
}

.stat-box span {
    display: block;
    font-size: 1.5rem;
    font-weight: bold;
    color: #4CAF50;
}

.stat-box .state-label {
    color: #2196F3;
}

.advanced-section {
    display: flex;
    gap: 0.5rem;
    margin-bottom: 1rem;
}

.btn-info {
    background: #2196F3;
    color: white;
    padding: 0.5rem 1rem;
    border: none;
    border-radius: 4px;
    cursor: pointer;
    font-size: 0.9rem;
    flex: 1;
    transition: all 0.3s;
}

.btn-info:hover {
    background: #1976D2;
    transform: translateY(-1px);
}

.btn-sm {
    padding: 0.4rem 0.8rem;
    font-size: 0.85rem;
}

.card-footer {
    padding: 1rem;
    background: #f9f9f9;
    border-top: 1px solid #eee;
    font-size: 0.85rem;
    color: #666;
}

.card-footer small {
    display: block;
    line-height: 1.5;
}
```

═════════════════════════════════════════════════════════════════════════════
C. CÓDIGO JAVASCRIPT
═════════════════════════════════════════════════════════════════════════════

Agregar a scripts.js o en un bloque <script> en index.html:

```javascript
// ════════════════════════════════════════════════════════════════════════
// Dashboard Cleanup Controller
// ════════════════════════════════════════════════════════════════════════

class DashboardCleanupController {
    constructor() {
        this.isRunning = false;
        this.frameCount = 0;
        this.startTime = null;
        this.timerInterval = null;
        
        this.setupEventListeners();
    }
    
    setupEventListeners() {
        // Botones principales
        document.getElementById('btn-dashboard-start')?.addEventListener('click', () => {
            this.start();
        });
        
        document.getElementById('btn-dashboard-stop')?.addEventListener('click', () => {
            this.stop();
        });
        
        // Botones auxiliares
        document.getElementById('btn-dashboard-info')?.addEventListener('click', () => {
            this.showInfo();
        });
        
        document.getElementById('btn-dashboard-monitor')?.addEventListener('click', () => {
            this.switchToMonitor();
        });
    }
    
    start() {
        console.log('[DashboardCleanup] Initiating...');
        
        // Enviar comando al backend
        if (typeof ws !== 'undefined' && ws.readyState === WebSocket.OPEN) {
            ws.send('sim:start:healthy');
            
            // Actualizar UI
            this.isRunning = true;
            this.frameCount = 0;
            this.startTime = Date.now();
            this.updateUI();
            
            // Iniciar timer para actualizar estadísticas
            this.startTimer();
            
            console.log('[DashboardCleanup] ✅ Cleanup started');
        } else {
            console.error('[DashboardCleanup] WebSocket not connected');
            alert('⚠️ WebSocket no conectado. Conecta primero.');
        }
    }
    
    stop() {
        console.log('[DashboardCleanup] Stopping...');
        
        if (typeof ws !== 'undefined' && ws.readyState === WebSocket.OPEN) {
            ws.send('sim:stop:healthy');
            
            this.isRunning = false;
            this.updateUI();
            this.stopTimer();
            
            console.log('[DashboardCleanup] ✅ Cleanup stopped');
        }
    }
    
    updateUI() {
        const startBtn = document.getElementById('btn-dashboard-start');
        const stopBtn = document.getElementById('btn-dashboard-stop');
        const statusBadge = document.querySelector('.status-badge');
        const stateLabel = document.getElementById('dashboard-state');
        
        if (this.isRunning) {
            startBtn?.setAttribute('disabled', 'disabled');
            stopBtn?.removeAttribute('disabled');
            statusBadge?.classList.add('active');
            statusBadge?.textContent = 'Activo';
            stateLabel?.textContent = '🟢 Enviando mensajes';
            stateLabel?.style.color = '#4CAF50';
        } else {
            startBtn?.removeAttribute('disabled');
            stopBtn?.setAttribute('disabled', 'disabled');
            statusBadge?.classList.remove('active');
            statusBadge?.textContent = 'Detenido';
            stateLabel?.textContent = '🔴 Inactivo';
            stateLabel?.style.color = '#f44336';
        }
    }
    
    startTimer() {
        if (this.timerInterval) clearInterval(this.timerInterval);
        
        this.timerInterval = setInterval(() => {
            if (this.isRunning && this.startTime) {
                const elapsed = Math.floor((Date.now() - this.startTime) / 1000);
                const minutes = Math.floor(elapsed / 60);
                const seconds = elapsed % 60;
                
                const timeDisplay = `${minutes}:${seconds.toString().padStart(2, '0')}`;
                document.getElementById('dashboard-time').textContent = timeDisplay;
                
                // Estimar frames basado en mensajes cíclicos
                // 5 mensajes @ ~20-100ms = ~100-150 frames/segundo
                const estimatedFrames = elapsed * 100;
                document.getElementById('dashboard-frames').textContent = estimatedFrames;
            }
        }, 1000);
    }
    
    stopTimer() {
        if (this.timerInterval) {
            clearInterval(this.timerInterval);
            this.timerInterval = null;
        }
    }
    
    showInfo() {
        console.log('[DashboardCleanup] Requesting message info...');
        
        if (typeof ws !== 'undefined' && ws.readyState === WebSocket.OPEN) {
            ws.send('sim:dashboard:info');
            
            // Mostrar modal o panel con la información
            alert(`📋 Dashboard Cleanup Enviando:\n
            ✓ 0x1F5 @ 20ms - TCM Park\n
            ✓ 0x1A1 @ 50ms - ABS OK\n
            ✓ 0x430 @ 100ms - Airbag OK\n
            ✓ 0x19D @ 25ms - Engine OK\n
            ✓ 0x34A @ 100ms - TPMS OK\n\n
            Abre Console (F12) para ver detalles.`);
        }
    }
    
    switchToMonitor() {
        console.log('[DashboardCleanup] Switching to Monitor tab...');
        
        // Cambiar a tab Monitor
        const monitorTab = document.querySelector('[href="#monitor"]');
        if (monitorTab) {
            monitorTab.click();
            
            // Resaltar IDs que estamos enviando
            setTimeout(() => {
                console.log('[Monitor] Busca estos IDs: 0x1F5, 0x1A1, 0x430, 0x19D, 0x34A');
            }, 100);
        }
    }
}

// Inicializar cuando DOM esté listo
document.addEventListener('DOMContentLoaded', () => {
    window.dashboardCleanup = new DashboardCleanupController();
    console.log('[DashboardCleanup] Controller initialized');
});

// Escuchar mensajes del backend
if (typeof ws !== 'undefined') {
    const originalOnMessage = ws.onmessage;
    ws.onmessage = function(event) {
        if (originalOnMessage) originalOnMessage.call(this, event);
        
        // Actualizar estadísticas si recibimos respuestas del backend
        if (event.data.includes('healthy_status')) {
            try {
                const status = JSON.parse(event.data);
                document.getElementById('dashboard-frames').textContent = status.frames_sent || 0;
            } catch (e) {
                // JSON parse error, ignorar
            }
        }
    };
}
```

═════════════════════════════════════════════════════════════════════════════
D. INTEGRACIÓN EN index.html
═════════════════════════════════════════════════════════════════════════════

UBICACIÓN EXACTA:

1. Busca: <div id="reveng" class="tab-content">
2. Dentro de ese div, encuentra: <div class="cards-grid">
3. Antes de </div> (cierre del cards-grid), pega el HTML del card
4. Al final de </body>, antes de </html>, asegúrate de que se cargan:
   - El archivo de estilos con el CSS
   - El archivo JavaScript con este código

ORDEN DE CARGA:
  └─ <link rel="stylesheet" href="styles.css">
  └─ <script src="scripts.js"></script>
  └─ El card HTML estará iniciado cuando `DOMContentLoaded` dispare

═════════════════════════════════════════════════════════════════════════════
E. FLUJO DE USUARIO
═════════════════════════════════════════════════════════════════════════════

1. Usuario abre tab REVENG
2. Ve card "Dashboard Cleanup" con botón verde "🚀 Iniciar Cleanup"
3. Click en botón
   → JavaScript: DashboardCleanup.start()
   → Envía WebSocket: ws.send('sim:start:healthy')
   → Backend inicia HealthyVehicleSimulator
   → Comienza envío cíclico de 5 mensajes CAN

4. Card actualiza:
   - Botón de Inicio se deshabilita
   - Botón de Parada se activa
   - Status badge cambia a "Activo" (amarillo pulsante)
   - Contador de tiempo comienza
   - Contador de frames aumenta

5. Backend envía logs al WebSocket:
   "[SIM] 🚀 Dashboard cleanup iniciado..."
   "[SIM] Enviando: TCM Park, ABS OK, ..."
   
6. Estos logs aparecen en la consola del frontend

7. Usuario puede:
   - Presionar botón "📊 Ver en Monitor" para cambiar a Monitor tab
   - Presionar botón "ℹ️ Detalles" para ver info de mensajes
   - Presionar botón "🛑 Detener" para parar

8. Resultado:
   - Dashboard del vehículo simulado se limpia
   - Testigos desaparecen
   - ECM cree que todo funciona
   - Sistema listo para comandos de arranque

═════════════════════════════════════════════════════════════════════════════
F. EJEMPLO COMPLETO MÍNIMO
═════════════════════════════════════════════════════════════════════════════

Si solo quieres algo simple en consola:

```javascript
// En Console del navegador (F12):

// Iniciar
ws.send("sim:start:dashboard");

// Ver estado
ws.send("sim:status");

// Ver información detallada
ws.send("sim:dashboard:info");

// Detener
ws.send("sim:stop:healthy");
```

═════════════════════════════════════════════════════════════════════════════
