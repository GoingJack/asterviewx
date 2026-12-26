#include "YuvOpenGLWidget.h"

#include <QMutexLocker>
#include <QSurfaceFormat>
#include <QTimer>

#include <algorithm>
#include <cstring>

namespace {

constexpr GLfloat kVertices[] = {
    // x, y, u, v
    -1.0f, -1.0f, 0.0f, 1.0f,
     1.0f, -1.0f, 1.0f, 1.0f,
    -1.0f,  1.0f, 0.0f, 0.0f,
     1.0f,  1.0f, 1.0f, 0.0f,
};

const char* kVertexShader = R"(
  attribute vec2 position;
  attribute vec2 texCoord;
  varying vec2 uv;
  void main() {
    uv = texCoord;
    gl_Position = vec4(position, 0.0, 1.0);
  }
)";

const char* kFragmentShader = R"(
  #ifdef GL_ES
  precision mediump float;
  #endif
  uniform sampler2D textureY;
  uniform sampler2D textureU;
  uniform sampler2D textureV;
  varying vec2 uv;
  void main() {
    float y = texture2D(textureY, uv).r - 0.0625;
    float u = texture2D(textureU, uv).r - 0.5;
    float v = texture2D(textureV, uv).r - 0.5;
    vec3 rgb;
    rgb.r = 1.1644 * y + 1.7927 * v;
    rgb.g = 1.1644 * y - 0.2132 * u - 0.5329 * v;
    rgb.b = 1.1644 * y + 2.1124 * u;
    gl_FragColor = vec4(rgb, 1.0);
  }
)";

}  // namespace

YuvOpenGLWidget::YuvOpenGLWidget(QWidget* parent)
    : QOpenGLWidget(parent), vertexBuffer_(QOpenGLBuffer::VertexBuffer) {
  setMinimumSize(320, 180);
  setAutoFillBackground(false);
  fpsClock_.start();
  auto* fpsTimer = new QTimer(this);
  fpsTimer->setInterval(500);
  connect(fpsTimer, &QTimer::timeout, this, [this] {
    const qint64 elapsed = fpsClock_.restart();
    const double fps = elapsed > 0
                           ? renderedFrames_ * 1000.0 / static_cast<double>(elapsed)
                           : 0.0;
    renderedFrames_ = 0;
    emit renderFpsChanged(fps);
  });
  fpsTimer->start();
}

YuvOpenGLWidget::~YuvOpenGLWidget() {
  if (!isValid()) return;
  makeCurrent();
  destroyTextures();
  vertexBuffer_.destroy();
  doneCurrent();
}

void YuvOpenGLWidget::present(VideoFramePtr frame) {
  if (frame && !frame->size.isEmpty()) ++renderedFrames_;
  {
    QMutexLocker lock(&pendingMutex_);
    pendingFrame_ = std::move(frame);
  }
  update();
}

void YuvOpenGLWidget::clearFrame() {
  {
    QMutexLocker lock(&pendingMutex_);
    pendingFrame_.reset();
    displayedFrame_.reset();
  }
  update();
}

void YuvOpenGLWidget::showEvent(QShowEvent* event) {
  QOpenGLWidget::showEvent(event);
  // A missing context prevents initializeGL (and shader diagnostics) from
  // running at all. Give Qt a chance to create the native surface first.
  QTimer::singleShot(200, this, [this] {
    if (isVisible() && !isValid()) emit initializationFailed();
  });
}

void YuvOpenGLWidget::initializeGL() {
  initializeOpenGLFunctions();
  const QSurfaceFormat format = context()->format();
  planeFormat_ = (context()->isOpenGLES() || format.majorVersion() < 3)
                     ? GL_LUMINANCE
                     : GL_RED;
  glDisable(GL_DEPTH_TEST);
  glClearColor(0.0f, 0.0f, 0.0f, 1.0f);

  if (!vertexBuffer_.create() || !vertexBuffer_.bind()) {
    emit initializationFailed();
    return;
  }
  vertexBuffer_.allocate(kVertices, sizeof(kVertices));
  initializeShader();
}

void YuvOpenGLWidget::paintGL() {
  VideoFramePtr nextFrame;
  {
    QMutexLocker lock(&pendingMutex_);
    if (pendingFrame_) {
      nextFrame.swap(pendingFrame_);
      displayedFrame_ = nextFrame;
    } else {
      nextFrame = displayedFrame_;
    }
  }

  glViewport(0, 0, width() * devicePixelRatioF(), height() * devicePixelRatioF());
  glClear(GL_COLOR_BUFFER_BIT);
  if (!shader_.isLinked() || !nextFrame || nextFrame->size.isEmpty()) return;

  if (textureSize_ != nextFrame->size || textures_[0] == 0) {
    initializeTextures(nextFrame->size);
  }

  shader_.bind();
  vertexBuffer_.bind();
  for (int i = 0; i < 3; ++i) uploadPlane(i, *nextFrame);

  const QRect viewport = fittedViewport(nextFrame->size);
  const qreal ratio = devicePixelRatioF();
  glViewport(static_cast<GLint>(viewport.x() * ratio),
             static_cast<GLint>((height() - viewport.y() - viewport.height()) * ratio),
             static_cast<GLsizei>(viewport.width() * ratio),
             static_cast<GLsizei>(viewport.height() * ratio));
  glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
  shader_.release();
}

void YuvOpenGLWidget::resizeGL(int, int) { update(); }

void YuvOpenGLWidget::initializeShader() {
  if (!shader_.addShaderFromSourceCode(QOpenGLShader::Vertex, kVertexShader) ||
      !shader_.addShaderFromSourceCode(QOpenGLShader::Fragment, kFragmentShader) ||
      !shader_.link()) {
    qWarning("YUV shader initialization failed: %s", qPrintable(shader_.log()));
    emit initializationFailed();
    return;
  }
  shader_.bind();
  shader_.setUniformValue("textureY", 0);
  shader_.setUniformValue("textureU", 1);
  shader_.setUniformValue("textureV", 2);
  shader_.enableAttributeArray("position");
  shader_.setAttributeBuffer("position", GL_FLOAT, 0, 2, 4 * sizeof(GLfloat));
  shader_.enableAttributeArray("texCoord");
  shader_.setAttributeBuffer("texCoord", GL_FLOAT, 2 * sizeof(GLfloat), 2,
                             4 * sizeof(GLfloat));
  shader_.release();
}

void YuvOpenGLWidget::initializeTextures(const QSize& size) {
  destroyTextures();
  textureSize_ = size;
  glGenTextures(3, textures_);
  glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
  for (int i = 0; i < 3; ++i) {
    const QSize planeSize = i == 0 ? size : QSize(size.width() / 2, size.height() / 2);
    glActiveTexture(GL_TEXTURE0 + i);
    glBindTexture(GL_TEXTURE_2D, textures_[i]);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, planeFormat_, planeSize.width(), planeSize.height(),
                 0, planeFormat_, GL_UNSIGNED_BYTE, nullptr);
  }
}

void YuvOpenGLWidget::destroyTextures() {
  if (textures_[0] || textures_[1] || textures_[2]) glDeleteTextures(3, textures_);
  std::fill(std::begin(textures_), std::end(textures_), 0U);
  textureSize_ = {};
}

void YuvOpenGLWidget::uploadPlane(int index, const VideoFrame& frame) {
  const QSize size = index == 0 ? frame.size
                                : QSize(frame.size.width() / 2, frame.size.height() / 2);
  const int rowBytes = size.width();
  const int sourceStride = static_cast<int>(frame.pitches[index]);
  const int rows = size.height();
  const auto* pixels = reinterpret_cast<const char*>(frame.planes[index].get());
  // I420 planes are allowed to have padding at the end of every row.  Using
  // GL_UNPACK_ROW_LENGTH works on most drivers, but a few macOS/Intel paths
  // still sample that padding at the bottom edge, which appears as a coloured
  // (often green) line. Upload a tightly packed plane instead.
  if (sourceStride != rowBytes) {
    QByteArray& packed = uploadBuffers_[index];
    packed.resize(rowBytes * rows);
    for (int row = 0; row < rows; ++row) {
      std::memcpy(packed.data() + row * rowBytes,
                  pixels + row * sourceStride, rowBytes);
    }
    pixels = packed.constData();
  }
  glActiveTexture(GL_TEXTURE0 + index);
  glBindTexture(GL_TEXTURE_2D, textures_[index]);
  glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
  glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, size.width(), size.height(), planeFormat_,
                  GL_UNSIGNED_BYTE, pixels);
}

QRect YuvOpenGLWidget::fittedViewport(const QSize& frameSize) const {
  if (frameSize.isEmpty() || width() <= 0 || height() <= 0) return rect();
  const double frameRatio = static_cast<double>(frameSize.width()) / frameSize.height();
  const double widgetRatio = static_cast<double>(width()) / height();
  if (widgetRatio > frameRatio) {
    const int fittedWidth = static_cast<int>(height() * frameRatio);
    return QRect((width() - fittedWidth) / 2, 0, fittedWidth, height());
  }
  const int fittedHeight = static_cast<int>(width() / frameRatio);
  return QRect(0, (height() - fittedHeight) / 2, width(), fittedHeight);
}
